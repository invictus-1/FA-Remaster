#include "held_off.h"  // [lean]
#include "world.h"
#include "hitch_log.h"

#include "cinematic.h"  // [setons77]
#include "setons_astra_misc.h"  // [setonsastra]
#include "marks.h"

#include "cpu_times.h"

#include <chrono>

#include "dds.h"

#include <algorithm>
#include <array>  // [snowhitch]
#include <cctype>  // [glitches]
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>  // [lift]
#include <limits>  // [nightlight]

#include "core/vfs.h"
#include "sim/map_overlay.h"  // [lift]
#include "effect_files.h"
#include "remasters.h"
#include "ground.h"
#include "snow_ground.h"  // [snow ground]
#include "volfx_log.h"  // (MOHO64_DEBUG_VOLFX)
#include "bp_reader.h"  // [dents]
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {

namespace {
// [glitches] (World::finishedSlabFade) The UEF's build glow slab: "/effects/Entities/UEFBuildEffect/UEFBuildEffect02_proj.bp"
// in any case (the effects' blueprints are paths as the scripts wrote them).
bool BuildGlowSlab(const std::string& blueprint) {
  static const char kName[] = "uefbuildeffect02_proj";
  const size_t n = sizeof kName - 1;
  if (blueprint.size() < n) return false;
  for (size_t at = 0; at + n <= blueprint.size(); ++at) {
    size_t k = 0;
    while (k < n && std::tolower(static_cast<unsigned char>(blueprint[at + k])) == kName[k]) ++k;
    if (k == n) return true;
  }
  return false;
}
}  // namespace

// How far the reading of the surround's scenery has come (ReadSurroundScenery).
struct World::SceneryRead {
  std::string name, why;
  std::vector<MapProp> list;
  bool found = false, read = false, asked = false;
  std::future<void> reading;  // (the file read and unpacked beside the frames)
  size_t at = 0;              // (of the list: laid so far)
  std::unordered_map<std::string, const Model*> kindModels;
  std::unordered_map<uint64_t, uint32_t> cellOf;  // (a square's number among surroundCells_, by its column and row)
  std::unordered_map<std::string, uint32_t> kindNumbers;  // [props]
  int inside = 0, unread = 0, trees = 0, steps = 0;
  std::vector<int> treesIn;  // [surshadow] (checks: the trees in each square, MOHO64_DEBUG_SURROUND_TREES)
  float farthestTree = 0;
  double ms = 0, most = 0;  // (of the frames' own time)
  ~SceneryRead() {
    if (reading.valid()) reading.wait();
  }
};

World::World(gfx::Device* device, const moho::Vfs* vfs)
    : textures(device, vfs),
      terrain(device, &textures),
      water(device, &textures),
      models(device, vfs, &textures),
      meshes(device, &textures),
      particles(device, vfs, &textures),
      ribbons(device, vfs, &textures),
      decals(device, vfs, &textures),
      lights(device, vfs),
      effects(&particles, &ribbons, &decals, &lights, &models),
      icons(device, vfs),
      draw(device),
      drawOnWater(device),
      drawOnBlack(device),
      ao(device),
      post(device),
      sunMask(device),  // [shadowmask]
      air(device),
      rays(device),
      bounce(device),
      aboveMap(device),  // [softbounce]
      screenBounce(device),  // [screenlight]
      glow(device),  // [glowlight]
      blasts(device),
      debris(device, &textures),
      outlines(device),
      dust(device),
      build(device),
      exhausts(device, vfs),  // (unitsfx)
      clouds(device),
      cloudZoomDraw(device),  // (cloudzoom)
      motion(device),
      upscaler(device),
      dof(device),
      fsr3(device),
      framegen(device),
      skyDraw(device),
      falling(device),
      planetAir(device),
      grass(device),
      wildlifeDraw(device),
      sight(device),
      shafts(device),
      tracks(device),
      trackField(device, &textures),
      plantLife(device),  // [plants]
      wakes(device),
      hullWash(device),  // [hulls]
      fxMirror(device),  // [fxmirror]
      ranges(device),
      placedDraw(device, &models),
      orders(device, &textures),
      shadows(device),
      smokeMap(device),
      volumes(device, vfs, &textures),
      device_(device),
      vfs_(vfs),
      energy(device),
      plasma(device),
      photoFinish(device),  // (photolook)
      horizon(device),  // [horizon]
      leaves(device),  // [seasons]
      sunlight(device),  // [sunlight]
      streams(device, &textures) {  // [stream]
  particles.rampGlow = [this](const std::string& ramp) { return lights.RampGlow(ramp); };  // (what is hot: lit smoke's fires, heat shimmer)
  // (movement dust: how each kind of unit moves, from its blueprint)
  dust.readBlueprint = [this](const std::string& id, BpValue* out) {
    auto file = textures.ReadFile(models.UnitBlueprintPath(id));
    return file && ReadBlueprintFile(*file, out);
  };
  effects.readBlueprint = [this](const std::string& what, BpValue* out) {  // [shotlight]
    auto file = textures.ReadFile(!what.empty() && what[0] == '/' ? what : models.UnitBlueprintPath(what));
    return file && ReadBlueprintFile(*file, out);
  };
  wear.readBlueprint = dust.readBlueprint;  // [unit dirt] (how each kind of unit moves: what takes mud)
  water.surf.readBlueprint = dust.readBlueprint;  // ([surf] which units are ships, and how fast they go)
  volumes.rampGlow = [this](const std::string& ramp) { return lights.RampGlow(ramp); };    // (volume explosions: a nuke's flash's hue)
  volumes.groundAt = [this](float x, float z) { return std::max(LandHeight(x, z), map.water.present ? map.water.elevation : -1e9f); };  // [airblast]
}

World::~World() {
  if (surroundAhead_.valid()) surroundAhead_.wait();  // [surahead] (it reads the map and the surround: before they go)
  if (framegenAsked_) device_->SetFrameGeneration({});
  astraSetons.Close(device_);  // [setonsv123]
}

// [m1crest] [m1finish] A map prop's model, looked up once a kind (World::Open's map props, ReadSurroundScenery's): where the map's
// look file gives its blueprint a crest (`crest`: MapLook::Crest), the crest's or its slope form's (that form not to be read: the
// crest's); else, as before, the season's blueprint's. Its overlay finish noted (MeshRenderer::NoteFinish: nothing without one).
static const Model* PropKindModel(ModelCache& models, MeshRenderer& meshes, const MapLook& look, const SeasonLook& seasonal, const std::string* crest,
                                  const std::string& blueprint) {
  if (!crest) {
    const std::string drawn = seasonal.Prop(blueprint);
    const Model* model = models.Blueprint(drawn);
    meshes.NoteFinish(model, drawn, blueprint);
    return model;
  }
  const Model* model = models.Blueprint(*crest);
  const std::string* full = model->ok ? nullptr : look.CrestOfSlope(*crest);
  if (full) {
    fprintf(stderr, "render: the map's look file: %s cannot be read: %s drawn in its place\n", crest->c_str(), full->c_str());
    model = models.Blueprint(*full);
  }
  if (!model->ok) {  // (neither form read: the map's own, as without the look file)
    fprintf(stderr, "render: the map's look file: %s cannot be read: %s drawn\n", full ? full->c_str() : crest->c_str(), blueprint.c_str());
    return PropKindModel(models, meshes, look, seasonal, nullptr, blueprint);
  }
  meshes.NoteFinish(model, full ? *full : *crest, full ? *full : *crest);
  return model;
}

bool World::Open(const std::string& mapPath, const Options& options, std::string* error) {
  // (how long each step of opening takes, for the log: loading is measured like the frames)
  auto stepStart = std::chrono::steady_clock::now();
  std::string steps;
  auto step = [&](const char* name) {
    const auto now = std::chrono::steady_clock::now();
    char b[96];
    snprintf(b, sizeof b, "%s%s %.2f s", steps.empty() ? "" : ", ", name, std::chrono::duration<double>(now - stepStart).count());
    steps += b;
    stepStart = now;
  };
  // the pipelines of everything opened made together at the end, their shaders compiled first on several cores
  // where the cache lacks them (gfx: a pipeline batch; ended on the way out too, should the opening fail)
  // [setonsdefault] (before anything of this map is made)
  astraMap = setonsAstraMap && astra_misc::IsSetonsR(mapPath);
  terrain.astraMap = water.astraMap = meshes.astraMap = grass.astraMap = streams.astraMap = surround.astraMap = astraMap;
  // [legacycampaign] an original campaign map in its own look: /maps/scca_* or /maps/x1ca_* (cinematic.h); [legacycore] one of
  // the game's skirmish maps: /maps/scmp_* or /maps/x1mp_*
  const std::string lowPath = moho::Vfs::Normalize(mapPath);
  const bool campaignMap = lowPath.starts_with("/maps/scca_") || lowPath.starts_with("/maps/x1ca_");
  const bool coreMap = lowPath.starts_with("/maps/scmp_") || lowPath.starts_with("/maps/x1mp_");
  legacyMap = (legacyCampaign && campaignMap) || (legacyCore && coreMap);
  terrain.legacyLook = legacyMap;
  if (legacyMap)
    printf("render: %s in the %s own look (no remaster's surround, overlay or ground)\n", mapPath.c_str(), coreMap ? "original's" : "campaign's");
  // [m1finish] the overlay's prop finishes (map_look.h), from its materials.json's props as OpenOverlay reads that file: here,
  // before the models' shaders are made, which take their blocks only when some prop has one (not in the campaign's own look)
  // [mapwater] and its water's own colours (map_water.h), by which the water's pipelines are made
  meshes.finishes = PropFinishes{};
  water.colours = waterColoursWanted;  // (the map tool's; else none)
  waterColoursOwn_ = {}, std::fill(groundTimesOwn_, groundTimesOwn_ + 3, 1.0f);  // [ownlight]
  if (mapOverlay && !legacyMap && mapPath.find_last_of('/') != std::string::npos) {
    auto read = [&](const char* name) {  // ("": none)
      if (overlayFrom.empty()) return vfs_->ReadFile(mapPath.substr(0, mapPath.find_last_of('/') + 1) + "overlay/" + name).value_or(std::string());
      std::ifstream in(overlayFrom + "/" + name, std::ios::binary);
      return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    std::string materials = astraMap && setonsAstraLight ? read("materials_astra.json") : std::string();
    if (materials.empty()) materials = read("materials.json");
    JsonValue json;
    std::string why;
    if (!materials.empty() && ReadJson(materials, &json, &why)) {
      meshes.finishes = ReadPropFinishes(json["props"]);
      water.colours = ReadWaterColours(json["water"]);
      if (water.colours.given) printf("render: the map's own water colours: %s\n", WriteWaterColours(water.colours).c_str());
      // [ownlight]
      const JsonValue& own = json["own_light"];
      waterColoursMap_ = water.colours;
      waterColoursOwn_ = ReadWaterColours(own["water"]);
      if (waterColoursOwn_.given && !water.colours.given) {
        fprintf(stderr, "render: the map's own_light has a \"water\" and the map has none: not used\n");
        waterColoursOwn_ = {};
      }
      if (const JsonValue& ground = own["ground"]; ground.items.size() == 3)
        for (size_t k = 0; k < 3; ++k) groundTimesOwn_[k] = static_cast<float>(std::clamp(ground.items[k].NumberOr(1), 0.0, 4.0));
      if (waterColoursOwn_.given || groundTimesOwn_[0] != 1 || groundTimesOwn_[1] != 1 || groundTimesOwn_[2] != 1)
        printf("render: in the map's own light: the ground's tints times %.3f, %.3f, %.3f%s%s\n", groundTimesOwn_[0], groundTimesOwn_[1], groundTimesOwn_[2],
               waterColoursOwn_.given ? "; its water " : "", waterColoursOwn_.given ? WriteWaterColours(waterColoursOwn_).c_str() : "");
    }
  }
  // [m1look] the map's look file (map_look.h), in the map's folder as its surround's json is beside it: read before the
  // pipelines are made, the decals' ([m1road]) and the water's ([m1foam]) taking it; not in the campaign's own look; none
  // there: everything off, and nothing said
  mapLook = MapLook{};
  if (!legacyMap && mapPath.find_last_of('/') != std::string::npos) {
    const std::string lookPath = mapPath.substr(0, mapPath.find_last_of('/') + 1) + "look.json";
    if (auto text = vfs_->ReadFile(lookPath)) {
      std::string why;
      if (mapLook.Read(*text, &why)) {
        printf("render: %s: %s\n", lookPath.c_str(), mapLook.Describe().c_str());
        // [m1crest] the study's crest models beside it (aliases.json, slopes.json): only with the look file read
        const std::string folder = lookPath.substr(0, lookPath.size() - 9);
        if (auto aliases = vfs_->ReadFile(folder + "aliases.json")) {
          if (mapLook.ReadCrests(*aliases, vfs_->ReadFile(folder + "slopes.json").value_or(std::string()), &why))
            printf("render: %saliases.json: %zu crests, %zu places of their slope forms\n", folder.c_str(), mapLook.crests.size(), mapLook.slopes.size());
          else
            fprintf(stderr, "render: %saliases.json: %s (no crests)\n", folder.c_str(), why.c_str());
        }
      } else {
        fprintf(stderr, "render: %s: %s (not read: nothing of it is taken)\n", lookPath.c_str(), why.c_str());
      }
    }
  }
  decals.road = mapLook.road;      // [m1road]
  water.shoreFoam = mapLook.foam;  // [m1foam]
  terrain.groundLook = mapLook.ground;  // [m1ground]
  device_->BeginPipelineBatch();
  struct Batch {
    gfx::Device* device;
    bool open = true;
    ~Batch() {
      if (open) device->EndPipelineBatch(nullptr);
    }
  } batch{device_};
  if (!draw.Init(error) || !drawOnWater.Init(error) || !drawOnBlack.Init(error) || !meshes.Init(error) || !particles.Init(error) || !ribbons.Init(error) || !decals.Init(error) || !icons.Init(error) ||
      !ao.Init(error) || !air.Init(error) || !clouds.Init(error) || !motion.Init(error) || !post.Init(error) || !upscaler.Init(error) || !skyDraw.Init(error) || !falling.Init(error) || !sight.Init(error) || !shafts.Init(error) || !tracks.Init(error) || !wakes.Init(error) || !ranges.Init(error) || !placedDraw.Init(error) || !orders.Init(error) || !outlines.Init(error)) {
    *error = "shader: " + *error;
    return false;
  }
  step("shaders");
  effects.verbose = options.verbose;
  effects.SetTracks(&tracks);
  effects.SetBlasts(&blasts);
  effects.isProp = [this](uint32_t id) { return IsProp(id); };  // [scars] (a flash made on a prop is no explosion)
  // [fogbeam] (what hangs on a thing in no list: shown by what the army sees of its place now)
  effects.nearView = [this](Vec3 p, float size) { return RideSeen(p, size); };  // [fxstill] (within 40 of a view of the last frame)
  effects.farFromViews = [this](Vec3 p, float cutoff) { return PastCutoff(p, cutoff); };  // [fxfar]
  effects.seenAt = [this](Vec3 p) {
    return !haveMap_ || !sight.On() || sight.SeenAt(p.x / static_cast<float>(map.width), p.z / static_cast<float>(map.height));
  };
  // [whitecaps] (what hangs on a ship's bones follows its hull riding the lifted waves: as the unit's drawing, RideWaves)
  effects.drawnAt = [this](const std::string& blueprint, const FrameUnit& u, const Model* model, Vec3* position, Quat* orientation) {
    const bool building = blueprint.size() > 2 && (blueprint[2] == 'b' || blueprint[2] == 'B');
    return !building && !u.dead && RideWaves(model, position, orientation, nullptr, nullptr, u.id);
  };
  effects.aheadOfDrawnAt = [this](const Frame& frame) { RideAhead(frame); };  // [bobahead]
  effects.readFreshKinds = [this](const Frame& frame) { ReadFreshKinds(frame); };  // [freshkinds]
  effects.SetBuild(&build);
  effects.SetExhausts(&exhausts);  // (unitsfx)
  tracks.deep = &trackField;  // (deep tracks: the prints go there while they are on)
  trackField.picture = [this](const std::string& name) { return decals.Picture(name); };
  trackField.groundHeight = [this](float x, float z) { return map.Height(x, z); };
  ribbons.tracks.groundHeight = [this](float x, float z) { return map.Height(Clamp(x, 0, static_cast<float>(map.width)), Clamp(z, 0, static_cast<float>(map.height))); };
  ribbons.tracks.waterHeight = [this](float x, float z) {  // (nothing is burnt past the map's edge: as over water)
    if (x < 0 || z < 0 || x > static_cast<float>(map.width) || z > static_cast<float>(map.height)) return 1e9f;
    return map.water.present ? map.water.elevation : -1e9f;
  };
  if (!options.displayTable.empty()) {
    const int levels = models.LoadDisplayTable(options.displayTable);
    if (levels) printf("render: %d model levels named by the simulation's blueprints (%s)\n", levels, options.displayTable.c_str());
    else fprintf(stderr, "render: display table %s: no DISPLAY lines found\n", options.displayTable.c_str());
  }
  if (!mapPath.empty()) {
    auto file = vfs_->ReadFile(mapPath);
    if (!file) {
      *error = "map " + mapPath + ": file not found";
      return false;
    }
    std::string why;
    if (surroundAhead_.valid()) surroundAhead_.get();  // [surahead] (the map before's, never taken: let go of before its heights are)
    surroundEarly_ = false;
    if (!LoadMap(*file, &map, &why)) {
      *error = "map " + mapPath + ": " + why;
      return false;
    }
    // [mapfx] the map's own looping effects, where it has them (World::MapEffect)
    mapEffects_.clear();
    if (!legacyMap && mapPath.size() > 6 && mapPath.compare(mapPath.size() - 6, 6, ".scmap") == 0) {  // ([legacycampaign] not)
      const std::string fxPath = mapPath.substr(0, mapPath.size() - 6) + "_fx.json";
      if (auto text = vfs_->ReadFile(fxPath)) {
        JsonValue list;
        std::string why;
        if (!ReadJson(*text, &list, &why)) {
          fprintf(stderr, "render: %s: %s (not played)\n", fxPath.c_str(), why.c_str());
        } else {
          for (const JsonValue& e : list.items) {
            MapEffect fx;
            fx.emitter = e["emitter"].StringOr("");
            const JsonValue& at = e["at"];
            if (fx.emitter.empty() || at.items.size() < 3) continue;
            fx.at = {static_cast<float>(at.items[0].NumberOr(0)), static_cast<float>(at.items[1].NumberOr(0)), static_cast<float>(at.items[2].NumberOr(0))};
            const float turn = static_cast<float>(e["turn"].NumberOr(0)) * 3.14159265f / 180;
            fx.turn = {0, std::sin(turn * 0.5f), 0, std::cos(turn * 0.5f)};
            fx.scale = static_cast<float>(e["scale"].NumberOr(1));
            mapEffects_.push_back(fx);
          }
          printf("render: %zu looping effects of the map from %s\n", mapEffects_.size(), fxPath.c_str());
        }
      }
    }
    // the map's render-only props, where it has them (scmap.h, LoadDecor): after its own, so the simulation's prop numbers
    // still name the same ones
    decorFrom_ = map.props.size();  // [underfoot] (those after the .scmap's own are the render-only ones)
    if (!legacyMap && mapPath.size() > 6 && mapPath.compare(mapPath.size() - 6, 6, ".scmap") == 0) {  // ([legacycampaign] not)
      const std::string decorPath = mapPath.substr(0, mapPath.size() - 6) + "_decor.bin";
      if (auto decor = vfs_->ReadFile(decorPath)) {
        const size_t before = map.props.size();
        if (LoadDecor(*decor, &map.props, &why))
          printf("render: %zu render-only props from %s\n", map.props.size() - before, decorPath.c_str());
        else
          fprintf(stderr, "render: %s: %s (not drawn)\n", decorPath.c_str(), why.c_str());
      }
    }
    OpenOverlay(mapPath);  // [lift]
    step("map file");
    // [setonsv123] her SETONS_R's look and masks (setons_astra_look.h), before the ground's, the surround's and the streams'
    // shaders are made: they take them where read, else the first part's shapes
    astraSetons.Close(device_);
    if (astraMap) {
      const std::string root = std::string(kRemasteredMaps) + "/SETONS_R/astra/";
      std::string no;
      if (astraSetons.Open(device_, [&](const std::string& file) { return vfs_->ReadFile(root + file); },
                           map.water.present ? map.water.elevation : std::nanf(""), &no))
        printf("render: Astra's SETONS_R: her look and masks read (%s)\n", root.c_str());
      else
        fprintf(stderr, "render: Astra's SETONS_R: her look and masks not read (%s): her first shapes stand\n", no.c_str());
    }
    terrain.astraSetons = surround.astraSetons = streams.astraSetons = models.astraSetons = &astraSetons;
    terrain.mapPath = mapPath;  // (by which the remastered ground's remap.json is looked up)
    terrain.season = season;    // [seasons] (its materials, cover and mud read for it; its props below)
    seasonOpen_ = season;
    terrain.lean = LeanSettings();  // [lean] (before their pipelines are made)
    water.lean = !terrain.lean ? 0 : waterDetail || waterFxMirror ? 1 : 2;
    if (!terrain.Load(&map, &why)) {
      *error = "terrain: " + why;
      return false;
    }
    if (!propLooksGiven.by.empty()) SetPropLooks(propLooksGiven);  // [texedit] (the season's props are known now)
    if (options.lodPixels > 0) terrain.quadPixels = options.lodPixels, terrain.finerRidges = false;  // ([ridges] as asked for)
    distantLand.Forget(map, mapPath);  // (beyondland: read from this map as opened; the land far off made when it is wanted)
    surround.Forget();                 // (surround: looked for when it is first wanted)
    water.ocean.outside.heights = {};  // [seastrip] (its picture is gone with it: Begin says the new one)
    water.ocean.outside.scale = 0;
    horizon.land.heights = {}, horizon.land.scale = 0;  // [fogland] (the same)
    surroundTried_ = false;
    edge_.known = false;  // [edgelive]
    ForgetSurroundScenery();
    // [surahead] the surround read ahead, on a thread of its own beside the rest of the load: the files' reading and
    // unpacking, the join to the map's edge, and the map's upper layer by its layers. It reads the map as loaded and
    // the ground's layers as Load left them, and writes the surround alone, which nothing else touches until it is taken.
    // ([edgelive] with the machinery or the mirrored land chosen too: the player may change it in the match)
    ReadSurroundAhead();
    step("ground");
    if (!water.Load(&map, &why)) {
      *error = "water: " + why;
      return false;
    }
    // [groundfix] the surf on as the map opens: its shore field begun now on a thread of its own (the rest of the map
    // loading meanwhile), not the first frame
    if (surf && look == Look::Modern && map.water.present) water.surf.StartField();
    haveMap_ = true;
    volumes.Clear();  // (volume explosions: none of the map before)
    temporalBefore_ = false;  // (the temporal upscaler: nothing of the map before is used)
    raysGround_ = false, ceilingOf_ = 0;  // (the ray tracing scene's ground: made again when it is next wanted)
    shadows.Forget();     // [cardcost] (no far cascade of the map before is kept)
    aboveMap.Forget();  // [softbounce]
    tracks.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));
    trackField.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));
    trackField.waterLevel = map.water.present ? map.water.elevation : -1e9f;
    plantLife.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));  // [plants]
    printf("render: map %s: %dx%d, look %s, %zu props, %zu decals\n", mapPath.c_str(), map.width, map.height, map.shader.c_str(), map.props.size(),
           map.decals.size());
    {  // the ground's lowest and highest (for what the map lies in)
      float low = 1e30f, high = -1e30f;
      for (int z = 0; z <= map.height; z += 2)
        for (int x = 0; x <= map.width; x += 2) {
          const float h = map.Height(static_cast<float>(x), static_cast<float>(z));
          low = std::min(low, h);
          high = std::max(high, h);
        }
      groundMiddle_ = (low + high) * 0.5f;
      ranges.low = low;
      ranges.high = high;
      // where mist lies: on the water, or on the lowest twentieth of a dry map's ground; it thins
      // over a fifth of the way up to the high ground (the height nine tenths of the map lie under)
      std::vector<float> heights;
      for (int z = 0; z <= map.height; z += 4)
        for (int x = 0; x <= map.width; x += 4) heights.push_back(map.Height(static_cast<float>(x), static_cast<float>(z)));
      std::sort(heights.begin(), heights.end());
      mistFloor_ = map.water.present ? map.water.elevation : heights[heights.size() / 20];
      mistDepth_ = std::clamp((heights[heights.size() * 9 / 10] - mistFloor_) * 0.2f, 1.5f, 12.0f);
    }
    if (map.water.present)
      particles.SetWater(map.water.elevation, [this](float x, float z) {
        return map.Height(Clamp(x, 0, static_cast<float>(map.width)), Clamp(z, 0, static_cast<float>(map.height)));
      });
    if (map.water.present) decals.SetWater(terrain.WaterMap(), terrain.WaterRamp(), static_cast<float>(map.width), static_cast<float>(map.height));
    decals.waterLevel = map.water.present ? map.water.elevation : -1e9f;
    decals.SetGround(terrain.HeightTexture(), terrain.HeightUnit(), static_cast<float>(map.width), static_cast<float>(map.height));  // [steep]
    decals.groundHeight = [this](float x, float z) { return map.Height(Clamp(x, 0, static_cast<float>(map.width)), Clamp(z, 0, static_cast<float>(map.height))); };
    decals.neverSeen = [this](float x, float z) { return sightShown && NeverSeen(x, z); };  // (not on the minimap's ground: that picture is kept)
    // [iconzoom] (the symbols come in by the zoom of the ground or the water under a unit, as the original's)
    icons.groundHeight = [this](float x, float z) {
      const float h = map.Height(Clamp(x, 0, static_cast<float>(map.width)), Clamp(z, 0, static_cast<float>(map.height)));
      return map.water.present ? std::max(h, map.water.elevation) : h;
    };
    // (the blasts and the debris: on the ground and the water of this map)
    blasts.Clear();
    debris.Clear();
    rocks.Begin(0);  // [rockhits] (this map's rocks found the first time they are wanted: MakeRocks)
    blasts.waterLevel = debris.waterLevel = decals.waterLevel;
    blasts.groundHeight = debris.groundHeight = decals.groundHeight;
    debris.mapWidth = static_cast<float>(map.width);
    debris.mapHeight = static_cast<float>(map.height);
    // (movement dust: on this map's ground and water; where its ground is dusty worked out the first frame it is on)
    dust.waterLevel = decals.waterLevel;
    dust.groundHeight = decals.groundHeight;
    dust.SetMap(&map, legacyMap ? std::string() : mapPath, [this](const std::string& path) { return textures.ReadFile(path); });
    wear.ForgetGround();  // [unit dirt] (the ground's kinds under the units: worked out again the first frame it is on)
    // the map's own decals: albedo ones (pictures over the ground's colour) and normal ones (its sculpting)
    decals.hotMetal = false;  // (hot metal: the map's own scorches are no fresh marks; Begin sets it again)
    std::string mapDecals = !options.mapDecals.empty() ? options.mapDecals
                                  : !mapDecalsWanted.empty() ? mapDecalsWanted  // [maptool]
                                  : !terrain.MapDecalsGiven().empty() ? terrain.MapDecalsGiven() : std::string(legacyMap && coreMap ? "all" : "normals");  // ([legacycore] the painted ones too, as the original lays them)
    if (const std::string_view known[] = {"normals", "all", "albedo", "off", "own", "mixed", "corner"}; std::find(std::begin(known), std::end(known), mapDecals) == std::end(known)) {
      fprintf(stderr, "render: the map's decals \"%s\": not a word known here, laid as with \"normals\"\n", mapDecals.c_str());  // [mixeddecals]
      mapDecals = "normals";
    }
    // [oldmarks] (not where a test or the map tool says which are laid)
    oldMarks_.clear();
    oldMarksTurn_ = options.decalTurn;
    oldMarksRange_ = options.decalRange;
    const bool keepOld = options.mapDecals.empty() && mapDecalsWanted.empty() && options.decalFilter.empty() &&
                         (mapDecals == "normals" || mapDecals == "own" || mapDecals == "mixed");
    if (mapDecals != "off") {
      int laid = 0, withOurs = 0;
      for (const MapDecal& d : map.decals) {
        if (d.type != 1 && d.type != 2) continue;
        if (keepOld && !Decals::IsDepositMark(d.textures[0])) oldMarks_.push_back(static_cast<size_t>(&d - map.decals.data()));  // (taken back below when laid as it is)
        if (!options.decalFilter.empty() && d.textures[0].find(options.decalFilter) == std::string::npos) continue;
        // [m1streets] (with the default mode, the normal decals alone: the albedo decals the map's look file names as its
        // streets laid too)
        const bool mixed = mapDecals == "mixed";         // [mixeddecals] (as "own", and the relief ones without a picture of ours as with "normals")
        const bool own = mapDecals == "own" || mixed;  // [owndecals] (the decals the map's entry has a picture of ours for, laid with it; no other)
        const bool street = (mapDecals == "normals" || own) && d.type == 1 && mapLook.Street(d.textures[0]);
        if ((mapDecals == "albedo" && d.type != 1) || (mapDecals == "normals" && d.type != 2 && !street)) continue;  // one kind alone
        const std::string* picture = &d.textures[0];
        if (own && !street) {
          const auto ours = terrain.MapDecalPictures().find(moho::Vfs::Normalize(d.textures[0]));
          const bool named = ours != terrain.MapDecalPictures().end();
          if (named ? ours->second.empty() : !(mixed && d.type == 2)) continue;  // (named, but ours not installed: never the game's; not named: a relief one of "mixed" alone)
          if (named) picture = &ours->second, ++withOurs;
        }
        const float heading = d.rotation.y * options.decalTurn;
        Vec3 centre = d.position;
        if (mapDecals == "corner") {  // the position as the corner the decal is turned about
          const float c = std::cos(heading), s = std::sin(heading), hx = d.scale.x * 0.5f, hz = d.scale.z * 0.5f;
          centre.x += hx * c + hz * s;
          centre.z += -hx * s + hz * c;
        }
        centre.y = map.Height(Clamp(centre.x, 0, static_cast<float>(map.width)), Clamp(centre.z, 0, static_cast<float>(map.height)));
        const bool ok = d.type == 2 ? decals.AddNormal(*picture, centre, d.scale.x, d.scale.z, heading, d.cutoffLod * options.decalRange)
                                    : decals.Add(*picture, centre, d.scale.x, d.scale.z, heading, d.cutoffLod * options.decalRange);
        if (ok && d.nearCutoffLod > 0) decals.SetNearCutoff(decals.LastAdded(), d.nearCutoffLod * options.decalRange);  // [decalfade]
        if (ok && street) decals.SetStreet(decals.LastAdded());  // [m1streets]
        if (ok && keepOld && picture != &d.textures[0]) decals.SetLookOnly(decals.LastAdded(), 2);  // [oldmarks]
        if (ok && keepOld && picture == &d.textures[0] && !oldMarks_.empty() && oldMarks_.back() == static_cast<size_t>(&d - map.decals.data())) oldMarks_.pop_back();
        if (ok) ++laid;
      }
      printf("render: %d of the map's %zu decals laid\n", laid, map.decals.size());
      if (withOurs) printf("render: of them with a picture of ours: %d (\"%s\")\n", withOurs, mapDecals.c_str());  // [mixeddecals]
    }
    for (const auto& cube : map.environmentCubemaps)
      if (cube.first == "<default>") environment_ = textures.Get(cube.second);
    step("water, decals, mist");
    planetAir.SetMap(map);  // [planetair]
    // the map's props (trees, rocks, wrecks): where each stands does not change
    // ([seasons] each drawn by the season's blueprint where the season lists one: SeasonLook::Prop; the simulation keeps
    // the map's own)
    const SeasonLook& seasonal = terrain.SeasonOf();
    {  // (their models' files read on the worker threads first, all together)
      std::vector<std::string> kinds;
      std::unordered_set<std::string> seen;
      for (const MapProp& p : map.props) {
        const std::string* crest = mapLook.Crest(p.blueprint, p.position.x, p.position.z);  // [m1crest] (none: null)
        if (seen.insert(crest ? *crest : p.blueprint).second) kinds.push_back(crest ? *crest : seasonal.Prop(p.blueprint));
      }
      models.PrefetchBlueprints(kinds);
    }
    step("props' files read");
    std::unordered_map<std::string, const Model*> kindModels;  // (each kind looked up once, not once a prop)
    std::unordered_map<std::string, bool> loneKinds;
    auto loneKind = [&loneKinds](const std::string& blueprint) {
      auto known = loneKinds.find(blueprint);
      return known != loneKinds.end() ? known->second : loneKinds.emplace(blueprint, IsLoneTree(blueprint)).first->second;
    };
    int lifted = 0;
    for (const MapProp& p : map.props) {
      const std::string* crest = mapLook.Crest(p.blueprint, p.position.x, p.position.z);  // [m1crest] (none: null, the kind as before)
      const std::string& kindName = crest ? *crest : p.blueprint;
      auto known = kindModels.find(kindName);
      const Model* model = known != kindModels.end() ? known->second : kindModels.emplace(kindName, PropKindModel(models, meshes, mapLook, seasonal, crest, p.blueprint)).first->second;
      if (!model->ok) {  // (kept in the list all the same: the simulation names a prop by its place in it)
        props_.push_back({nullptr, Mat4::Identity()});
        continue;
      }
      // [proplift] (Options::propsAsGame) where the game has it: the props' script lifts a prop stored below the ground onto it as the game starts
      // (/lua/sim/Prop.lua OnCreate, "terrain correction": below GetTerrainHeight it is warped up to it), so a map drawn
      // without a game shows its props as every game does (a game's own move comes as the simulation's change all the same).
      // Only one sunk by more than a twentieth of a unit: the editor stands props on the ground, and the last bits of its
      // height and ours differ
      float y = p.position.y;
      const float ground = map.Height(Clamp(p.position.x, 0, static_cast<float>(map.width)), Clamp(p.position.z, 0, static_cast<float>(map.height)));
      if (options.propsAsGame && y < ground - 0.05f) {
        y = ground;
        ++lifted;
      }
      const Vec3 s = p.scale * model->scale;
      Mat4 world = {{{p.axisX.x * s.x, p.axisY.x * s.y, p.axisZ.x * s.z, p.position.x},
                     {p.axisX.y * s.x, p.axisY.y * s.y, p.axisZ.y * s.z, y},
                     {p.axisX.z * s.x, p.axisY.z * s.y, p.axisZ.z * s.z, p.position.z},
                     {0, 0, 0, 1}}};
      // [setons77] Seton's two outlet rock groups (Astra's run77, in her SETONS_R: astraMap). Rotate the render basis around the existing origin.
      if (astraMap && (p.blueprint=="/maps/SETONS_R/env/props/rockset_a_b_prop.bp" || p.blueprint=="/maps/setons_r/env/props/rockset_a_b_prop.bp") &&
          ((std::abs(p.position.x-822.403f)<.01f && std::abs(p.position.z-478.032f)<.01f) ||
           (std::abs(p.position.x-201.597f)<.01f && std::abs(p.position.z-545.968f)<.01f))) {
        for(int k=0;k<3;++k){
          const float ax=world.m[0][k], az=world.m[2][k];
          const float runX=-.866025404f*ax+.5f*az;
          const float dip=p.position.x>512?.573576436f:-.573576436f;
          const float ay=world.m[1][k];
          world.m[0][k]=.819152044f*runX-dip*ay;
          world.m[1][k]=dip*runX+.819152044f*ay;
          world.m[2][k]=-.5f*ax-.866025404f*az;
        }
      }
      props_.push_back({model, world});
      props_.back().loneTree = !crest && loneKind(p.blueprint);  // [treedown]
    }
    if (lifted > 0) printf("render: %d of the map's props stored below the ground, drawn on it as the game lifts them (Prop.lua)\n", lifted);
    PlaceOverlayProps();  // [props] (after the map's own, as its render-only ones)
    step("props' models made");
    {  // [stream] the map's streams (stream_water.h): the props whose levels are a stream's water or its white water
      streams.Forget();
      // [stream mouth] (the sea and the ground, for carrying a stream that ends just above the sea on into it)
      streams.seaLevel = map.water.present ? map.water.elevation : -1e9f;
      streams.groundHeight = [this](float x, float z) { return map.Height(Clamp(x, 0, static_cast<float>(map.width)), Clamp(z, 0, static_cast<float>(map.height))); };
      grass.bareMap.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));  // [cover] (no cover on them)
      grass.SetHeights(map.heights, map.width, map.height, map.heightScale, map.water.present ? map.water.elevation : -1e9f);  // [plantlod]
      for (size_t i = 0; i < props_.size(); ++i)
        if (props_[i].model && !props_[i].model->lods.empty() && props_[i].model->lods[0].stream) {
          streams.Add(props_[i].model, props_[i].world, static_cast<uint32_t>(i));
          grass.bareMap.AddStream(props_[i].model, props_[i].world, &textures);  // [cover]
        }
      if (streams.Any()) printf("render: %d stream ribbons, %d of white water (World::streamWater)\n", streams.Count(false), streams.Count(true));
    }
    // ... listed by squares of the map
    propCellsX_ = std::max(1, static_cast<int>(std::ceil(static_cast<float>(map.width) / kPropCell)));
    propCellsZ_ = std::max(1, static_cast<int>(std::ceil(static_cast<float>(map.height) / kPropCell)));
    propCells_.assign(static_cast<size_t>(propCellsX_) * static_cast<size_t>(propCellsZ_), {});
    clearings_.clear();  // [underfoot] (nothing taken from the new map's squares yet)
    stood_.clear();      // [standrows]
    decorUnder_.clear();
    for (size_t i = 0; i < props_.size(); ++i) ListProp(&props_[i], static_cast<uint32_t>(i), false);
    textures.DropFetched();
    step("props listed by squares");
    {  // wildlife (wildlife.h): where the trees stand (each its place and its top over it), for the birds' woods and the fireflies
      std::vector<Vec4> trees;
      for (const PlacedProp& p : props_) {
        if (!p.model || p.model->lods.empty() || p.model->lods[0].sway <= 0) continue;
        const float scale = std::sqrt(p.world.m[0][1] * p.world.m[0][1] + p.world.m[1][1] * p.world.m[1][1] + p.world.m[2][1] * p.world.m[2][1]);
        if ((p.model->boundsMax.y - p.model->boundsMin.y) * scale < 1.0f) continue;  // (a tree, not the undergrowth)
        trees.push_back({p.world.m[0][3], p.world.m[1][3], p.world.m[2][3], p.model->boundsMax.y * scale});
      }
      std::vector<Wildlife::Roost> roosts;  // [m1roost] (the map's look file's gull roosts; none: the random tries)
      for (const MapLook::Roost& b : mapLook.birds) roosts.push_back({b.x, b.z, b.birds, b.reach});
      wildlifeDraw.SetMap(&map, trees, roosts);
      sunlight.SetWoods(trees, static_cast<float>(map.width), static_cast<float>(map.height));  // [sunlight] (where the woods are)
    }
    {  // [seasons] the trees the season's leaves fall from: in autumn, on a map with an autumn look, those the season draws
       // in its own look and the broadleaf trees by their names (seasons.h)
      std::vector<FallingLeaves::Tree> shedding;
      if (season == Season::Autumn && seasonal.listed)
        for (size_t i = 0; i < props_.size() && i < map.props.size(); ++i) {
          const PlacedProp& p = props_[i];
          if (!p.model || p.model->lods.empty() || p.model->lods[0].sway <= 0) continue;
          if (seasonal.Prop(map.props[i].blueprint) == map.props[i].blueprint && !Broadleaf(map.props[i].blueprint)) continue;
          const Vec3 up{p.world.m[0][1], p.world.m[1][1], p.world.m[2][1]}, side{p.world.m[0][0], p.world.m[1][0], p.world.m[2][0]};
          const float scale = Length(up), across = Length(side);
          const float height = (p.model->boundsMax.y - p.model->boundsMin.y) * scale;
          if (height < 1.5f) continue;  // (a tree, not the undergrowth)
          FallingLeaves::Tree t;
          t.foot = {p.world.m[0][3], p.world.m[1][3], p.world.m[2][3]};
          t.height = p.model->boundsMax.y * scale;
          t.crown = 0.5f * std::max(p.model->boundsMax.x - p.model->boundsMin.x, p.model->boundsMax.z - p.model->boundsMin.z) * across;
          t.low = 0.4f;
          t.key = static_cast<uint32_t>(i);
          shedding.push_back(t);
        }
      leaves.SetTrees(std::move(shedding), static_cast<float>(map.width), static_cast<float>(map.height), map.water.present ? map.water.elevation : -1e9f);
    }
    // the plants of the map's ground cover, where the visuals track has made them for it (its card atlas and table),
    // and where its trees stand (within the table's radius of each: more ferns and clumps, fewer flowers)
    plantsReady_ = false;
    if (treeMask_) device_->Destroy(treeMask_);
    treeMask_ = {};
    if (snowPropsAhead_.valid()) snowPropsAhead_.get();  // [snowhitch] (the last map's, being worked out ahead: let go of)
    if (snowProps_) device_->Destroy(snowProps_);  // [snow ground] (made again for this map's props when snow lies)
    snowProps_ = {};
    snowPropsMade_ = false;
    coverA_ = coverB_ = {};
    if (const JsonValue* cover = terrain.Cover()) {
      plantsReady_ = grass.SetPlants(*cover, &textures, kRemasteredTerrain);
      if (plantsReady_) grass.SetPlantModels(*cover, &textures, kRemasteredTerrain);  // [plantlod] (the cover's 3D plants)
      const int w = std::max(map.width / 2, 1), h = std::max(map.height / 2, 1);  // (as the density's pictures)
      std::vector<uint8_t> near(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
      const float radius = terrain.CoverTreeRadius(), texel = static_cast<float>(map.width) / static_cast<float>(w);
      const int reach = static_cast<int>(std::ceil(radius / texel));
      int trees = 0;
      for (const PlacedProp& p : props_) {
        if (!p.model || p.model->lods.empty() || p.model->lods[0].sway <= 0) continue;
        const float scale = std::sqrt(p.world.m[0][0] * p.world.m[0][0] + p.world.m[1][0] * p.world.m[1][0] + p.world.m[2][0] * p.world.m[2][0]);
        if ((p.model->boundsMax.y - p.model->boundsMin.y) * scale < 1.5f) continue;  // (a tree, not the undergrowth)
        ++trees;
        const float x = p.world.m[0][3] / texel, z = p.world.m[2][3] / texel;
        for (int dz = -reach; dz <= reach; ++dz)
          for (int dx = -reach; dx <= reach; ++dx) {
            const int tx = static_cast<int>(x) + dx, tz = static_cast<int>(z) + dz;
            if (tx < 0 || tz < 0 || tx >= w || tz >= h) continue;
            const float ex = (static_cast<float>(tx) + 0.5f - x) * texel, ez = (static_cast<float>(tz) + 0.5f - z) * texel;
            if (ex * ex + ez * ez <= radius * radius) near[static_cast<size_t>(tz) * static_cast<size_t>(w) + static_cast<size_t>(tx)] = 255;
          }
      }
      gfx::TextureDesc td;
      td.width = w;
      td.height = h;
      td.format = gfx::Format::R8;
      td.data = near.data();
      td.dataSize = near.size();
      treeMask_ = device_->CreateTexture(td);
      if (plantsReady_) printf("render: the ground cover's plants: %d trees near which they change\n", trees);
    }
  }
  if (haveMap_) {  // [restart] (the map as opened, for RestartGame)
    heightsAtOpen_ = map.heights;
    treeHeights_ = map.heights;  // [treeground]
    propsAtOpen_ = props_;
    decalsAtOpen_ = decals.lastOfMap = decals.LastAdded();
    depositsAtOpen_ = decals.Deposits().size();
  }
  sky_ = textures.SkyCube(haveMap_ ? map.skyCubemap : std::string());
  {  // the ring under a selected unit: a thin white circle, soft at both edges
    const int size = 128;
    std::vector<uint8_t> pixels(static_cast<size_t>(size) * size * 4, 255);
    for (int y = 0; y < size; ++y)
      for (int x = 0; x < size; ++x) {
        const float dx = (static_cast<float>(x) + 0.5f) / size * 2 - 1, dy = (static_cast<float>(y) + 0.5f) / size * 2 - 1;
        const float r = std::sqrt(dx * dx + dy * dy);
        const float a = Clamp((r - 0.86f) / 0.03f, 0, 1) * Clamp((0.985f - r) / 0.03f, 0, 1);
        pixels[(static_cast<size_t>(y) * size + static_cast<size_t>(x)) * 4 + 3] = static_cast<uint8_t>(a * 255.0f);
      }
    gfx::TextureDesc td;
    td.width = td.height = size;
    td.format = gfx::Format::RGBA8;
    td.data = pixels.data();
    td.dataSize = pixels.size();
    selectionRing_ = device_->CreateTexture(td);
    LoadBrackets();
  }
  step("sky and the rest");
  batch.open = false;
  if (!device_->EndPipelineBatch(error)) {
    *error = "shader: " + *error;
    return false;
  }
  step("shaders compiled");
  // [energy shields] on as the map opens: its shaders made now, not at the first bubble in play (after the batch, so that
  // where they cannot be made the map still opens, with the plain bubbles)
  if (energyShields) energy.Prepare();
  plasma.Prepare();  // [plasma]
  printf("render: opened in steps: %s\n", steps.c_str());  // ([logsink] information, not a warning)
  return true;
}

float World::AeonPoolLeft(Vec3 at, float* off) const {  // [aeonbuild] (Chris, 2026-12-22: the pool "slowly disappears and climbs onto the model")
  constexpr float kReach = 8 * 8;  // (a Colossus' pools lie at its feet)
  float nearest = kReach, fraction = 1;
  for (const std::vector<AeonSite>* sites : {&aeonSitesNew_, &aeonSites_})  // (this frame's first: one begun just now is only there)
    for (const AeonSite& s : *sites) {
      const float dx = s.at.x - at.x, dz = s.at.z - at.z, d = dx * dx + dz * dz;
      if (d < nearest) nearest = d, fraction = s.fraction;
    }
  if (off) *off = nearest < kReach ? std::sqrt(nearest) : 0.0f;
  // (whole up to a tenth, drawn in to the feet by four fifths, gone a little before the last plates close)
  const auto smooth = [](float x) { return x = std::clamp(x, 0.0f, 1.0f), x * x * (3 - 2 * x); };
  return (1 - 0.36f * smooth((fraction - 0.1f) / 0.7f)) * (1 - smooth((fraction - 0.78f) / 0.14f));
}

// [restart] (world.h) What a game added let go of, part by part, and the map put back as Open left it. A new game's clock
// begins again near 0, so what waits for a moment of the game (events, hits, props' changes, flashes) would otherwise wait
// or linger; and its entities' numbers and its blueprints' places in the frames are used again, so what is kept by them is
// forgotten.
void World::RestartGame() {
  if (!haveMap_) return;
  edge_.known = false;  // [edgelive] (the new game's edge at its first frame, as a map just opened)
  meshes.Begin();  // [lightcheck] (what it lists points into the beats of the game before)
  // the ground: the heights as the map was opened (the simulation laid some flat under its structures: ChangeGround), drawn
  // so by the next Begin (the height texture is written within a frame); the ray tracing scene's ground made again from them
  if (heightsAtOpen_.size() == map.heights.size()) {
    SurroundBeforeHeights(false);
    map.heights = heightsAtOpen_;
    treeHeights_ = heightsAtOpen_;  // [treeground]
    heightsRestored_ = true;
  }
  lift.Reset();  // [lift]
  levelled_.clear();
  stood_.clear();  // [standrows]
  stances_.clear();
  padSeats.Forget();  // [gateseat]
  raysGround_ = false, ceilingOf_ = 0;
  // the props: the map's as opened, each listed in its square again (each square's group kept, filled anew); nothing made
  // in the game (wreckage), nothing taken away under a structure; the snow's raster of them made again when it is wanted
  if (snowPropsAhead_.valid()) snowPropsAhead_.get();
  if (snowProps_) device_->Destroy(snowProps_);
  snowProps_ = {};
  snowPropsMade_ = false;
  props_ = propsAtOpen_;
  madeProps_.clear();
  pileProps_.clear();  // [debrispile]
  for (PropCell& cell : propCells_) {
    cell.ofMap.clear();
    cell.made.clear();
    cell.underfoot.clear();
    cell.changed = true;
  }
  for (size_t i = 0; i < props_.size(); ++i) ListProp(&props_[i], static_cast<uint32_t>(i), false);
  clearings_.clear();
  stood_.clear();  // [standrows]
  decorUnder_.clear();
  propEvents_.clear();
  propsKept_.clear();  // [devicelost] (the new game's own from here; its looks come with its SetLooks)
  heldProps_.clear();  // [wrecksseen]
  wreckPoses_.clear();  // [wreckpose]
  looksKept_.clear();
  recentProps_.clear();
  recentPruned_ = 0;
  propBeats_.clear();
  hotProps_.clear();
  hotOn_ = hotBefore_ = false;
  rocks.Forget();  // [rockhits] (the rocks unscarred, each back in its group: the squares are filled anew above)
  rockHitsNow_.clear();
  rockShotsStopped_.clear();
  rockShotsBefore_.clear();
  // the game's hits not yet shown, and what was kept of its units by their numbers
  combatPending_ = FrameCombat{};
  combat_ = FrameCombat{};
  hitsTaken = impactsTaken = hitsShown = impactsShown = propsChanged = propsGone = groundChanges = 0;
  shieldHits_.clear();
  warpSince_.clear();  // [warpin]
  reloadSeen_.clear();  // [reloadbars]
  shellHits_.clear();
  impactBorn_.clear();
  impactBornNext_.clear();
  shieldHurt_.clear(), hitSizes_.clear(), hitSizesNext_.clear();  // [serahit]
  aeonRung_.clear();
  aeonPools_.clear(), aeonSites_.clear(), aeonSitesNew_.clear();
  moving_.clear();
  hullsSeen_.clear();
  deaths_.clear();  // [fogglow] (the new game hands the same unit numbers out again: none of them has died in it)
  deathsTold_.clear();
  leftSlabs_.clear();
  buildingNow_.clear();
  remembered_.clear();
  rememberedFor_ = -1;
  rememberedGone.clear();
  pickables_.clear();
  ++pickablesStamp_;  // [pickonce]
  // what was looked up by the blueprints' places in the frames (SetLooks empties six; the new game's first looks come later)
  shotIcons_.clear();
  iconKinds_.clear();
  unitModels_.clear();
  unitKinds_.clear();  // [unitkinds]
  meshNames_.clear();  // [meshnames]
  shotModels_.clear();
  effects.ForgetShotKinds();  // [shotlight]
  entityModels_.clear();
  entityMeshes_.clear();
  originalShotModels_.clear();
  originalEntityModels_.clear();
  structureKind_.clear();
  kindsSeen_.clear(), shotsSeen_.clear(), kindsAhead_.clear(), unitsLater_.clear(), unitsWrecks_.clear();  // [unitslive]
  unitsAsked_ = false;
  shipKinds_.clear();  // [shipmotion]
  shipsNow_.clear();
  shotsKicked_.clear();
  shellHarm_.clear();
  shipsMotion.Clear();
  selections_.clear();
  shotsByUnit_.clear();
  // the lamps' levels as they faded
  lampLevels_.Clear();
  lampClock_ = -1;
  lampUnits_ = lampUnitsBefore_ = 0;
  lampUnitsSmooth_ = 0;
  nightShown_.clear();
  nightShownBefore_.clear();
  // the clock and what the weather has done to surfaces; what keeps frames before (the temporal upscaler, the light in the
  // air, the clouds) starts afresh with the next frame
  clock_ = 0;
  time_ = 0;
  weatherTime_ = -1;
  wet = snowLying = 0;
  tracksCovering_ = 0;
  lastWeatherKnown_ = false;
  stormSunNow_ = 0;
  weatherCut = cameraCut = true;
  // the parts (the debris first: its chunks' smoke trails are ribbons; the hot wrecks' smoke and the machinery's emitters
  // before the particles go)
  debris.Clear();
  heat.Off(&particles);
  machinery.Forget();
  effects.Clear();
  particles.Clear();  // (the map's looping effects started again by the next Render: KeepMapEffects)
  ribbons.Clear();
  decals.ForgetGame(decalsAtOpen_, depositsAtOpen_);
  lights.Forget();
  blasts.Clear();
  volumes.Clear();
  dust.Clear();
  build.Begin(0, false);
  wear.Forget();
  tracks.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));
  tracks.Forget();
  trackField.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));
  plantLife.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));
  water.ripples.SetMap(&map);
  water.surf.Forget();
  sight.Set({}, 0);
  shadows.Forget();
  aboveMap.Forget();  // [softbounce]
  // the interface's lists, as for a map just opened
  selected.clear();
  hover = 0xffffffffu;
  hoverKind = 0;
  ghosts.clear();
  lines.clear();
  rings.clear();
  userDecals.clear();
  placed.clear();
  orders.legs.clear();
  orders.marks.clear();
  ranges.groups.clear();
  std::fill(std::begin(playable), std::end(playable), 0.0f);
  barAnchors.clear();
  dyingDrawn = 0;
}

// [deathtest] (world.h)
void World::ForgetPlay() {
  if (!haveMap_) return;
  for (auto& made : madeProps_) UnlistProp(&made.second, made.first, true);
  for (auto kept = propsKept_.begin(); kept != propsKept_.end();) kept = kept->second.mapIndex < 0 ? propsKept_.erase(kept) : std::next(kept);
  madeProps_.clear();
  pileProps_.clear();
  propEvents_.clear();
  heldProps_.clear();
  wreckPoses_.clear();
  recentProps_.clear();
  recentPruned_ = 0;
  hotProps_.clear();
  hotOn_ = hotBefore_ = false;
  for (PropCell& cell : propCells_) cell.changed = true;  // (the rocks, each back in its group)
  rocks.Forget();
  rockHitsNow_.clear();
  rockShotsStopped_.clear();
  rockShotsBefore_.clear();
  moving_.clear();
  hullsSeen_.clear();
  deaths_.clear();
  deathsTold_.clear();
  lampLevels_.Clear();
  lampClock_ = -1;
  clock_ = 0;
  time_ = 0;
  weatherTime_ = -1;
  debris.Clear();
  heat.Off(&particles);
  machinery.Forget();
  effects.Clear();
  particles.Clear();
  ribbons.Clear();
  decals.ForgetGame(decalsAtOpen_, depositsAtOpen_);
  lights.Forget();
  blasts.Clear();
  volumes.Clear();
  dust.Clear();
  wear.Forget();
  tracks.Forget();
  trackField.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));
  plantLife.SetMap(static_cast<float>(map.width), static_cast<float>(map.height));
}

// [devicelost] (world.h)
void World::Keep(Kept* out, uint32_t tick) const {
  *out = Kept{};
  if (!haveMap_) return;
  out->valid = true;
  out->tick = tick;
  out->looks = looksKept_;
  // (the ground only where the game changed it: else the map's own, which the world made anew has)
  if (heightsAtOpen_.size() == map.heights.size() && map.heights != heightsAtOpen_) out->heights = map.heights;
  out->lift = lift.Keep();
  out->props.reserve(propsKept_.size());
  for (const auto& [key, event] : propsKept_) {
    Kept::Prop p;
    p.event = event;
    if (event.mapIndex < 0)
      if (auto made = madeProps_.find(event.id); made != madeProps_.end()) p.glowKnown = made->second.glowKnown, p.treeLift = made->second.treeLift;
    out->props.push_back(std::move(p));
  }
  std::sort(out->props.begin(), out->props.end(), [](const Kept::Prop& a, const Kept::Prop& b) {
    return a.event.tick != b.event.tick ? a.event.tick < b.event.tick : a.event.id < b.event.id;
  });
  out->propsPending.assign(propEvents_.begin(), propEvents_.end());
  effects.Keep(&out->effects, tick);
  decals.KeepScars(static_cast<double>(tick) * 0.1, &out->scars);  // [settled]
  out->wet = wet;
  out->snowLying = snowLying;
  out->selected = selected;
  out->hover = hover;
  out->hoverKind = hoverKind;
  out->ghosts = ghosts;
  out->lines = lines;
  out->rings = rings;
  out->userDecals = userDecals;
  out->placed = placed;
  out->borders = borders;
  out->orderTextures = orders.textures;
  out->orderLegs = orders.legs;
  out->orderMarks = orders.marks;
  out->orderNumbers[0] = orders.lineScale;
  out->orderNumbers[1] = orders.curveSmoothness;
  out->orderNumbers[2] = orders.markMinPixels;
  out->orderNumbers[3] = orders.markMaxPixels;
  out->orderSegments = orders.curveSegments;
  out->rangeGroups = ranges.groups;
  out->rangeZoom[0] = ranges.zoomNear;
  out->rangeZoom[1] = ranges.zoomFar;
  std::copy(std::begin(playable), std::end(playable), out->playable);
  out->iconColors = iconColors;
  out->lifeBars = lifeBars;
  out->workBars = workBars;
  out->unexplored = unexplored;
  out->iconsOn = iconsOn;
  out->remembered = remembered_;  // [lightcheck]
  out->rememberedFor = rememberedFor_;
  out->selectionMarks = selectionMarks;
}

void World::Give(const Kept& kept) {
  if (!haveMap_ || !kept.valid) return;
  if (!kept.looks.empty()) SetLooks(kept.looks);
  if (kindsSeen_.empty()) StepUnits();  // [unitslive] (its wrecks laid once, as the units chosen)
  // the ground as the game left it (drawn so by the next Begin, as RestartGame's; the ray tracing scene's ground from it)
  if (kept.heights.size() == map.heights.size() && kept.heights != map.heights) {
    const size_t row = static_cast<size_t>(map.width) + 1;
    bool edge = false;
    for (size_t i = 0; !edge && i < map.heights.size(); ++i)
      edge = (i < row || i + row >= map.heights.size() || i % row == 0 || i % row + 1 == row) && kept.heights[i] != map.heights[i];
    SurroundBeforeHeights(edge);
    map.heights = kept.heights;
    heightsRestored_ = true;
    raysGround_ = false, ceilingOf_ = 0;
  }
  lift.Give(kept.lift);
  remembered_ = kept.remembered;  // [lightcheck] (none of them of a frame of this world yet)
  for (auto& r : remembered_) r.second.stamp = 0xffffffffu;
  rememberedFor_ = kept.rememberedFor;
  // the scenery: each prop as the simulation last had it, laid at once (not at its beat: those are long past); a wreck
  // keeps the beat it was made at, by which it cools
  for (const Kept::Prop& p : kept.props) {
    ApplyPropEvent(p.event);
    if (p.event.mapIndex < 0 && p.event.kind != FramePropEvent::Destroy)
      if (auto made = madeProps_.find(p.event.id); made != madeProps_.end()) made->second.glowKnown = p.glowKnown, made->second.treeLift = p.treeLift;
  }
  recentProps_.clear();  // ([scars] none of them is of this moment: a flash on one is judged as on any other thing)
  recentPruned_ = 0;
  propsChanged = propsGone = 0;  // (counted since the map was opened: the game's own changes from here)
  for (const FramePropEvent& e : kept.propsPending) propEvents_.push_back(e);
  effects.Queue(std::vector<FrameEffectEvent>(kept.effects));
  // [settled] (the battle scars past their game's time, settled or weathering: laid as they were with the first frame)
  decals.GiveScars(kept.scars);
  wet = kept.wet;
  snowLying = kept.snowLying;
  selected = kept.selected;
  hover = kept.hover;
  hoverKind = kept.hoverKind;
  ghosts = kept.ghosts;
  lines = kept.lines;
  rings = kept.rings;
  userDecals = kept.userDecals;
  placed = kept.placed;
  borders = kept.borders;
  orders.textures = kept.orderTextures;
  orders.legs = kept.orderLegs;
  orders.marks = kept.orderMarks;
  orders.lineScale = kept.orderNumbers[0];
  orders.curveSmoothness = kept.orderNumbers[1];
  orders.markMinPixels = kept.orderNumbers[2];
  orders.markMaxPixels = kept.orderNumbers[3];
  orders.curveSegments = kept.orderSegments;
  ranges.groups = kept.rangeGroups;
  ranges.zoomNear = kept.rangeZoom[0];
  ranges.zoomFar = kept.rangeZoom[1];
  std::copy(std::begin(kept.playable), std::end(kept.playable), playable);
  iconColors = kept.iconColors;
  lifeBars = kept.lifeBars;
  workBars = kept.workBars;
  unexplored = kept.unexplored;
  iconsOn = kept.iconsOn;
  selectionMarks = kept.selectionMarks;
}

uint8_t World::MeshName(const Frame& frame, uint32_t mesh) {  // [meshnames]
  if (!mesh || mesh >= frame.blueprints->size()) return 0;
  if (mesh >= meshNames_.size()) meshNames_.resize(frame.blueprints->size(), 0);
  uint8_t& known = meshNames_[mesh];
  if (!known) {
    std::string set = (*frame.blueprints)[mesh];
    for (char& c : set) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    known = 1;
    if (set.find("shield") != std::string::npos) known |= 2;
    if (set.size() > 6 && set.compare(set.size() - 6, 6, "_cloak") == 0) known |= 4;
  }
  return known;
}

void World::SetLooks(const std::vector<BlueprintLook>& looks) {
  if (&looks != &looksKept_) looksKept_.insert(looksKept_.end(), looks.begin(), looks.end());  // [devicelost] (Keep)
  shotIcons_.clear();
  iconKinds_.clear();  // (what was looked up before may look different now)
  unitModels_.clear();
  unitKinds_.clear();  // [unitkinds]
  meshNames_.clear();  // [meshnames]
  shotModels_.clear();
  effects.ForgetShotKinds();  // [shotlight]
  entityModels_.clear();
  entityMeshes_.clear();
  originalShotModels_.clear();
  originalEntityModels_.clear();
  int units = 0;
  for (const BlueprintLook& look : looks) {
    models.SetLook(look);
    if (look.kind != 0) continue;
    icons.Define(models.UnitBlueprintPath(look.id), look.icon, look.iconPriority, look.iconFadeIn, look.selectionX, look.selectionZ, look.lifeBarSize,
                 look.lifeBarHeight, look.lifeBarOffset, look.selectionThickness, look.selectionOffset);
    ++units;
  }
  if (!looks.empty()) printf("render: %zu blueprints' looks from the simulation (%d of them units)\n", looks.size(), units);
  // [spikes] (readAhead) a game has begun: the pictures its battles will want made ahead, after the armies' own kinds (what
  // they build is asked for each frame from now, MakeAhead): the visuals track's scorches and craters and its particles'
  // pictures, where the remastered effects are on, and the game's particles' pictures that have no remastered twin (the
  // original effects: all of them). Each made as its first use would make it; they hold about a third of a gigabyte of the
  // card with the remastered effects. (Measured on SETONS_R, Chris's mods: 37 + 82 + 745 files.)
  if (!looks.empty() && readAhead && haveMap_ && !effectsAhead_) {
    effectsAhead_ = true;
    const bool remastered = effectsLook == EffectsLook::Remastered;
    std::vector<std::string> files;
    if (remastered)
      for (const char* folder : {"/remastered/env/common/decals", "/remastered/textures/particles"})
        for (std::string& f : vfs_->FindFiles(folder, "*.dds")) files.push_back(std::move(f));
    for (std::string& f : vfs_->FindFiles("/textures/particles", "*.dds"))
      if (!remastered || EffectFile(*vfs_, f, true) == f) files.push_back(std::move(f));  // (no remastered twin)
    // (and before the armies' kinds, the game's own pads' pictures, laid under the first buildings: a few megabytes)
    std::vector<std::string> pads = vfs_->FindFiles("/env/common/decals/tarmacs", "*.dds");
    printf("render: %zu of the effects' pictures and %zu of the pads' to be made ahead\n", files.size(), pads.size());
    // (asked for once the game's first frames are over, AheadBegun: those make the map's own props and units, and the
    // threads making ahead slowed them)
    aheadPads_ = std::move(pads);
    aheadPictures_ = std::move(files);
    aheadFrames_ = 0;
  }
}

// [spikes] (PrepareAhead) the game's first frames over: what was asked for meanwhile asked for now; true from then on
bool World::AheadBegun() {
  if (!effectsAhead_ || aheadFrames_ >= kAheadAfterFrames) return true;
  if (++aheadFrames_ < kAheadAfterFrames) return false;
  if (aheadRoom_) {  // (no room on the card: left to their first use, as before)
    ModelNeeds();
    textures.MakeAhead(aheadPads_);
    models.MakeAhead(aheadKinds_);
    textures.MakeAhead(aheadPictures_, true);
  }
  aheadPads_.clear();
  aheadKinds_.clear();
  aheadPictures_.clear();
  return true;
}

// [session] (world.h)
void World::MakeSessionModels(const std::vector<std::string>& unitIds, const std::vector<std::pair<std::string, std::string>>& props,
                              const std::atomic<bool>* stop) {
  const bool rayed = (rayReflections || rayLightShadows) && RaysReady();  // (their ray-traced structures too, where rays are used)
  ModelNeeds();
  if (kindsSeen_.empty() && originalUnits != models.UnitsPlain()) StepUnits();  // [unitslive] (before a game's first units)
  for (const std::string& id : unitIds) {
    if (stop && stop->load(std::memory_order_acquire)) return;
    const Model* m = models.Unit(id);
    kindsSeen_.insert(id);  // [unitslive]
    if (rayed) rays.PrepareModel(m);
  }
  for (const auto& p : props) {
    if (stop && stop->load(std::memory_order_acquire)) return;
    const Model* m = PropModel(p.first, p.second);
    if (rayed) rays.PrepareModel(m);
  }
}

// [spikes] (readAhead) the kinds an army may build, made ahead (ModelCache::MakeAhead)
void World::MakeAhead(const std::vector<std::string>& unitIds) {
  if (!readAhead || !haveMap_ || sidePicture || unitIds.empty()) return;
  kindsAhead_.insert(unitIds.begin(), unitIds.end());  // [unitslive]
  if (!aheadRoom_) return;  // (no room on the card: made at its first use, as before)
  if (effectsAhead_ && aheadFrames_ < kAheadAfterFrames) {  // (the game's first frames: asked for after them, AheadBegun)
    aheadKinds_.insert(aheadKinds_.end(), unitIds.begin(), unitIds.end());
    return;
  }
  ModelNeeds();
  models.MakeAhead(unitIds);
}

void World::LoadBrackets() {
  static const char* const kFiles[4] = {"player", "player_highlighted", "enemy", "neutral"};
  haveBrackets_ = true;
  for (int k = 0; k < 4; ++k) {
    const std::string path = std::string("/textures/ui/common/game/selection/selection_brackets_") + kFiles[k] + ".dds";
    auto file = vfs_->ReadFile(path);
    DdsImage image;
    std::vector<uint8_t> pixels;
    std::string error;
    if (!file || !ParseDds(*file, &image, &error) || !DecodeRgba(image, 0, &pixels) || image.width < 2 || image.height < 2) {
      haveBrackets_ = false;
      return;
    }
    // the picture holds all four corners: each quarter of it is one
    const int w = image.width / 2, h = image.height / 2;
    std::vector<uint8_t> corner(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    for (int c = 0; c < 4; ++c) {
      const int x0 = (c & 1) * w, y0 = (c >> 1) * h;
      for (int y = 0; y < h; ++y)
        std::memcpy(&corner[static_cast<size_t>(y) * static_cast<size_t>(w) * 4],
                    &pixels[(static_cast<size_t>(y0 + y) * static_cast<size_t>(image.width) + static_cast<size_t>(x0)) * 4], static_cast<size_t>(w) * 4);
      gfx::TextureDesc td;
      td.width = w;
      td.height = h;
      td.format = gfx::Format::RGBA8;
      td.data = corner.data();
      td.dataSize = corner.size();
      brackets_[k][c] = device_->CreateTexture(td);
    }
  }
}

// Four corner pieces about a unit, by the original's rule (docs/engine-answers.md, "render 23"):
// the selection rectangle has half sides SelectionSizeX and Z times 0.75 (without them: the mesh's
// half extents times 1.85), its centre moved by SelectionCenterOffset in the unit's own frame. On
// each of its corners sits, centred, a square piece of side 2 f M, M the larger half side and f the
// blueprint's SelectionThickness (else 0.2); f is raised so that a piece's half side is never under
// 3 pixels (ren_SelectBracketMinPixelSize; the engine's reading says pixels, its unit not read).
// [bracket54] The centre is the middle of the mesh's bounds as placed (x, z; the engine's "render 54": the original adds the
// offset to its mesh instance's world box's centre), not the unit's origin: the UEF commander's mesh lies forward of its
// origin, and its SelectionCenterOffsetZ -0.4 brings the box's middle back over its feet (Chris, 2026-11-04: "the yellow
// squre under the acu isn't centered"). The unit's place without a mesh.
void World::AddBrackets(int kind, Vec3 position, const Quat& orientation, const StrategicIcons::Kind& unit, const Model* model, bool inAir, uint32_t id) {
  const Vec3 place = position;
  if (inAir) position.y += 0.12f;  // (ren_SelectionHeightFudge: elsewhere the mark lies on the ground or the water)
  if (model && model->ok) {
    const Vec3 middle = Rotate(orientation, {(model->boundsMin.x + model->boundsMax.x) * 0.5f * model->scale, 0,
                                             (model->boundsMin.z + model->boundsMax.z) * 0.5f * model->scale});
    position.x += middle.x;
    position.z += middle.z;
  }
  float hx = unit.selectionX * 0.75f, hz = unit.selectionZ * 0.75f;
  if (!unit.selectionGiven && model && model->ok) {
    hx = (model->boundsMax.x - model->boundsMin.x) * 0.5f * model->scale * 1.85f;
    hz = (model->boundsMax.z - model->boundsMin.z) * 0.5f * model->scale * 1.85f;
  }
  const float* o = unit.selectionOffset;
  if (o[0] != 0 || o[1] != 0 || o[2] != 0) position = position + Rotate(orientation, {o[0], o[1], o[2]});
  const float most = std::max(hx, hz);
  if (most <= 0) return;
  float f = std::fabs(unit.selectionThickness) >= 0.00001f ? unit.selectionThickness : 0.2f;
  const Vec3 eye = camera.target + (camera.PixelRay(view.width * 0.5f, view.height * 0.5f, static_cast<float>(view.width), static_cast<float>(view.height)).direction * -camera.distance);
  const float perPixel = 2 * std::tan(camera.fovY * 0.5f) / static_cast<float>(std::max(view.height, 1)) * Length(position - eye);
  f = std::max(f, 3 * perPixel / most);
  const float piece = 2 * f * most;
  const Vec3 forward = Rotate(orientation, {0, 0, 1});
  const float heading = std::atan2(forward.x, forward.z);
  const Vec3 up = Rotate(orientation, {0, 1, 0});
  for (int c = 0; c < 4; ++c) {
    // (the quarter of the bracket's picture at (-X, -Z) is u 0..0.5, v 0..0.5; a mark's picture
    // has its top at the unit's back)
    const float sx = (c & 1) ? 1.0f : -1.0f, sz = (c >> 1) ? 1.0f : -1.0f;
    const Vec3 at = position + Rotate(orientation, {sx * hx, 0, sz * hz});
    decals.AddMark(brackets_[kind][c], at, piece, piece, heading, true, inAir ? &up : nullptr,
                   (uint64_t{id} + 1) << 4 | static_cast<uint64_t>(kind << 2 | c), place);
  }
}

// [lift] What floats rides the waves in the picture alone (ocean.h, Ocean::BobAt; World::oceanLift): a ship or a hover unit
// on the water rises and falls with the long waves under it and pitches and rolls with their slopes. [whitecaps] Its hull,
// shell, outline and lamps (the unit's drawing) and what hangs on its bones (Effects::drawnAt) are moved so. Not a building
// nor a dead unit (the callers say). False: left where the game has it.
// [hulls] A ship sits a little down in the sea (Chris, 2026-10-23: "floating on the water vs in the water"). The game puts a
// ship's place, its model's origin, at the water's level, and the models are made so (the original's water is a flat sheet
// it may see through): most of their hulls reach only a little under the origin (UES0103 0.14 world units, its flat bottom
// 0.09, against a hull side of about 0.43 to the deck), so that on the lifted waves the hull showed its whole side down to
// its bottom edge. Sunk until it draws as much as a hull of its beam does (0.35 of the beam to its keel, as a frigate's or a
// cruiser's: UES0103 0.08 down, UES0201 0.15, UES0302 0.5), never deeper than its hull already reaches (a hull made deep, as
// a battleship's, keeps nearly its own); never a unit above the water's level (a hover unit) nor one below it.
// [hull sit] And never more than half its freeboard: the height of its deck at its sides (Model::deckHeight) over the water
// (Chris's snapshot test of 25 October, item 10: the Seraphim T3 battleship, its deck 0.18 over its origin, was sunk 0.38 -
// its deck awash; "some ships sit too deep, mostly other factions'": the Seraphim's, the Aeon's and Cybran's low hulls).
static float HullSink(const Model* model) {
  const float keel = std::max(-model->boundsMin.y * model->scale, 0.0f);
  const float beam = (model->boundsMax.x - model->boundsMin.x) * model->scale;
  const float freeboard = model->deckHeight < 1e29f ? std::max(model->deckHeight * model->scale, 0.0f) : 1e30f;
  return std::clamp(0.35f * beam - keel, 0.0f, std::min(keel, 0.5f * freeboard));
}
// [serabuild] The Seraphim's factories' script holds what is built over its pad and lets it down as it is done (a slider on its
// first bone: CreateSeraphimFactoryBuildingEffects). In their newer look it is drawn on the pad where it stands: how far down from
// the pose's height, what is left of it near the end (what hovers: its height over the ground) let back in.
static float SeraLift(const Model& model, const Pose& pose, float fractionComplete) {
  if (fractionComplete >= 1 || !pose.nowCount || pose.now[0].bone != 0 || model.bones.empty() || model.lods.empty() || !model.lods[0].buildMap) return 0;
  const float at = pose.now[0].position[1], next = pose.nextCount && pose.next[0].bone == 0 ? pose.next[0].position[1] : at;
  const float rise = at + (next - at) * pose.blend - model.bones[0].position.y * model.scale, back = std::clamp((fractionComplete - 0.85f) / 0.15f, 0.0f, 1.0f);
  return std::max(rise, 0.0f) * (1 - back * back * (3 - 2 * back));
}

// [lowhull] How low a hull's deck lies over the water as it floats: 0 from a small ship's freeboard on, 1 where the waves run over
// it (the surfaced submarines, 0.01 to 0.05 units, and the smallest boats): their white on it is torn foam then, not the full
// line of a ship's side. The lowest of the larger ships, the Seraphim T3 battleship at 0.09, keeps its line.
static float LowHull(const Model* model) {
  if (!(model->deckHeight < 1e29f)) return 0;
  const float over = model->deckHeight * model->scale - HullSink(model);
  return std::clamp((0.08f - over) / 0.03f, 0.0f, 1.0f);
}

void World::ListHull(uint32_t id, const Model* model, Vec3 position, const Quat& orientation, const Ocean::Bob& rode) {
  // (its speed from where it was the frames before, eased)
  HullSeen& seen = hullsSeen_[id];
  const double dt = clock_ - seen.clock;
  if (dt > 1e-4 && dt < 1.0) seen.speed += (Length(Vec3{position.x - seen.place.x, 0, position.z - seen.place.z}) / static_cast<float>(dt) - seen.speed) * 0.2f;
  else if (dt != 0) seen.speed = 0;
  if (dt != 0) {
    seen.place = position;
    seen.clock = clock_;
  }
  seen.stamp = frameStamp_;
  const Vec3 middle = position + Rotate(orientation, (model->boundsMin + model->boundsMax) * (0.5f * model->scale));
  const Vec3 forward = Rotate(orientation, {0, 0, 1});
  water.ocean.AddHull(middle.x, middle.z, forward.x, forward.z, (model->boundsMax.z - model->boundsMin.z) * 0.46f * model->scale,
                      (model->boundsMax.x - model->boundsMin.x) * 0.46f * model->scale, seen.speed, rode, LowHull(model));
  // (those not seen for a while forgotten: looked for once in a while, not for every ship of a large navy)
  if (hullsSeen_.size() > 256 && frameStamp_ - hullsSwept_ >= 120) {
    hullsSwept_ = frameStamp_;
    for (auto it = hullsSeen_.begin(); it != hullsSeen_.end();) it = frameStamp_ - it->second.stamp > 600 ? hullsSeen_.erase(it) : std::next(it);
  }
}

// [rideseen] (world.h) In or near one of the last frame's views; with no view kept yet (the first frame): yes.
bool World::RideSeen(Vec3 position, float size) const {
  if (rideViews_.empty()) return true;
  const float r = size + kRideMargin;
  const Vec3 lo{position.x - r, position.y - r, position.z - r}, hi{position.x + r, position.y + r, position.z + r};
  for (const View& v : rideViews_)
    if (v.BoxVisible(lo, hi)) return true;
  return false;
}

// [fxfar] (world.h; measured as Particles::Update does: [fxcutoff] View::CutoffMeasure)
bool World::PastCutoff(Vec3 position, float cutoff) const {
  if (rideViews_.empty()) return false;
  const float beyond = cutoff * 1.1f + 10;
  auto within = [&](const View& v) { return v.CutoffMeasure(position) <= beyond; };
  // (this frame's as well: Begin has set it before the effects are gone through; a wheel zoom from far above crosses the
  // margin in one frame)
  if (within(view)) return false;
  for (const View& v : rideViews_)
    if (within(v)) return false;
  return true;
}

void World::RideAhead(const Frame& frame) {  // [bobahead] (the same questions as RideWaves and those who ask it)
  struct After {  // [shipmotion] (the ships moved on once their waves are summed)
    World* self;
    const Frame& frame;
    ~After() { self->StepShips(frame); }
  } after{this, frame};
  if (sidePicture || !haveMap_ || !water.ocean.Riding() || water.ocean.bobThreads == 1 || !frame.blueprints) return;
  rideAsks_.clear();
  for (const FrameUnit& u : frame.units) {
    if (std::fabs(u.position[1] - map.water.elevation) >= 0.5f || u.dead || !u.Seen()) continue;
    if (u.blueprint >= unitModels_.size() || !unitModels_[u.blueprint].known || u.blueprint >= frame.blueprints->size()) continue;
    const Model* model = unitModels_[u.blueprint].model;
    if (!model || !model->ok) continue;
    const std::string& id = (*frame.blueprints)[u.blueprint];
    if (id.size() > 2 && (id[2] == 'b' || id[2] == 'B')) continue;
    const Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
    const float across = std::max({size.x, size.z, 0.5f});
    if (!rideUnseen && !RideSeen({u.position[0], u.position[1], u.position[2]}, across)) continue;
    rideAsks_.push_back({u.position[0], u.position[2], across});
  }
  water.ocean.BobsAhead(rideAsks_);
}

const World::ShipKind& World::ShipKindOf(uint32_t blueprint, const std::string& id) {  // [shipmotion]
  if (blueprint >= shipKinds_.size()) shipKinds_.resize(static_cast<size_t>(blueprint) + 1);
  ShipKind& kind = shipKinds_[blueprint];
  if (kind.known) return kind;
  kind.known = true;
  BpValue bp;
  if (id.empty() || !dust.readBlueprint || !dust.readBlueprint(id, &bp)) return kind;
  const std::string motion = bp["Physics"]["MotionType"].StringOr(std::string());
  kind.hover = motion == "RULEUMT_Hover" || motion == "RULEUMT_AmphibiousFloating";
  kind.rides = kind.hover || motion == "RULEUMT_Water" || motion == "RULEUMT_SurfacingSub";
  if (kind.rides)
    for (const BpValue& w : bp["Weapon"].items) {
      std::string shell = w["ProjectileId"].StringOr(std::string());
      const float harm = static_cast<float>(w["Damage"].NumberOr(0));
      if (shell.empty() || harm <= 0) continue;
      for (char& c : shell) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      kind.shells.push_back({shell, harm});
    }
  return kind;
}

void World::StepShips(const Frame& frame) {  // [shipmotion] (ship_motion.h)
  if (sidePicture || extraView) return;
  if (!shipMotion || !haveMap_ || !water.ocean.Riding() || !frame.blueprints) {
    shipsMotion.Clear();
    return;
  }
  shipsNow_.clear();
  for (const FrameUnit& u : frame.units) {
    // (a place that is no number would go over into the ships near it, and stay in their springs)
    if (!(std::fabs(u.position[1] - map.water.elevation) < 0.5f) || !std::isfinite(u.position[0] + u.position[2]) || u.dead || !u.Seen()) continue;
    if (u.blueprint >= unitModels_.size() || !unitModels_[u.blueprint].known || u.blueprint >= frame.blueprints->size()) continue;
    const Model* model = unitModels_[u.blueprint].model;
    if (!model || !model->ok) continue;
    const ShipKind& kind = ShipKindOf(u.blueprint, (*frame.blueprints)[u.blueprint]);
    if (!kind.rides) continue;
    const Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
    const float across = std::max({size.x, size.z, 0.5f});
    ShipMotion::Ship s;
    s.id = u.id;
    s.place = {u.position[0], u.position[1], u.position[2]};
    if (!rideUnseen && !RideSeen(s.place, across)) continue;
    s.forward = Rotate(Quat{u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]}, {0, 0, 1});
    s.length = std::max(size.z, 0.5f);
    s.beam = std::max(size.x, 0.2f);
    s.hover = kind.hover;
    s.level = std::fabs(u.position[1] - map.water.elevation) < 0.02f;
    Ocean::Bob bob;
    s.still = u.fractionComplete < 1;  // (it lies level until it is finished, and goes over from there)
    if (!s.still && water.ocean.BobAt(s.place.x, s.place.z, across, &bob)) s.rise = bob.rise, s.slopeX = bob.slopeX, s.slopeZ = bob.slopeZ;
    if (s.hover && bob.rise == 0 && bob.slopeX == 0 && bob.slopeZ == 0) s.still = true;  // (a hover unit on the beach: no sea under it)
    shipsNow_.push_back(s);
  }
  const double moment = (static_cast<double>(frame.tick) + frame.blend) * 0.1;
  if (moment < shipsAt_) shotsKicked_.clear();  // (wound back: the same shots are fired again)
  shipsAt_ = moment;
  shipsMotion.Step((static_cast<double>(frame.tick) + frame.blend) * 0.1, shipsNow_);
}

void World::PushShips(const Frame& frame) {  // [shipmotion] (ship_motion.h)
  if (!shipMotion || sidePicture || extraView || !frame.blueprints || shipsNow_.empty()) return;
  auto lower = [](std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
  };
  std::unordered_map<uint32_t, const FrameUnit*> units;
  for (const FrameUnit& u : frame.units)
    if (shipsMotion.Known(u.id) && u.maxHealth > 0) units[u.id] = &u;
  auto placeOf = [](const FrameUnit& u) { return Vec3{u.position[0], u.position[1], u.position[2]}; };
  // its own guns: a shot new in this beat, from the nearest ship of the kind and army that fired it
  for (const FrameProjectile& p : frame.projectiles) {
    if (!p.hasPrevious || p.age >= 0.1f || !p.launcher || p.launcher >= frame.blueprints->size() || p.blueprint >= frame.blueprints->size()) continue;
    if (!shotsKicked_.try_emplace(p.id, frame.tick).second) continue;
    const ShipKind& kind = ShipKindOf(p.launcher, (*frame.blueprints)[p.launcher]);
    if (kind.shells.empty()) continue;
    const std::string shell = lower((*frame.blueprints)[p.blueprint]);
    float harm = 0;
    for (const auto& [name, damage] : kind.shells)
      if (name == shell) harm = std::max(harm, damage);
    if (harm <= 0) continue;
    shellHarm_[shell] = harm;
    const Vec3 muzzle{p.previous[0], p.previous[1], p.previous[2]};
    const FrameUnit* from = nullptr;
    float nearest = 1e9f;
    for (const auto& [id, u] : units) {
      if (u->blueprint != p.launcher || u->Army() != p.army) continue;
      const float far = Length(placeOf(*u) - muzzle);
      if (far < nearest || (far == nearest && from && id < from->id)) nearest = far, from = u;
    }
    if (from && nearest < 15) shipsMotion.Push(from->id, Vec3{-p.velocity[0], -p.velocity[1], -p.velocity[2]}, harm / from->maxHealth * std::min(harm * harm / (150.0f * 150.0f), 1.0f));  // (its big guns: the small quick ones hardly)
  }
  if (shotsKicked_.size() > 2048)
    for (auto it = shotsKicked_.begin(); it != shotsKicked_.end();) it = it->second + 20 < frame.tick || it->second > frame.tick ? shotsKicked_.erase(it) : std::next(it);
  // what hits it: a shell the way it flew, a blast from its middle
  for (const FrameHit& h : combat_.hits) {
    const auto it = units.find(h.target);
    if (it == units.end() || h.targetKind != 0 || h.beam || h.amount <= 0) continue;
    const Vec3 way = h.radius > 0 ? placeOf(*it->second) - Vec3{h.position[0], h.position[1], h.position[2]} : Vec3{h.direction[0], h.direction[1], h.direction[2]};
    shipsMotion.Push(h.target, way, h.amount / it->second->maxHealth);
  }
  // a near miss: the shell that fell into the water beside it
  for (const FrameImpact& m : combat_.impacts) {
    if (m.type != "Water" || m.kind != FrameImpact::Projectile) continue;
    const auto harm = shellHarm_.find(lower(m.projectile));
    if (harm == shellHarm_.end()) continue;
    for (const ShipMotion::Ship& s : shipsNow_) {
      const auto it = units.find(s.id);
      if (it == units.end()) continue;
      const Vec3 way{s.place.x - m.position[0], 0, s.place.z - m.position[2]};
      const float share = 1 - (Length(way) - s.length * 0.3f) / 3.5f;  // (none past some three units from its hull)
      if (share > 0) shipsMotion.Push(s.id, way + Vec3{0, 0.5f * Length(way), 0}, harm->second / it->second->maxHealth * std::min(share, 1.0f));
    }
  }
}

bool World::RideWaves(const Model* model, Vec3* position, Quat* orientation, Ocean::Bob* rode, float* sunk, uint32_t id) const {
  if (!model || !model->ok || !water.ocean.Riding() || !haveMap_ || std::fabs(position->y - map.water.elevation) >= 0.5f) return false;
  const Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
  if (!rideUnseen && !RideSeen(*position, std::max({size.x, size.z, 0.5f}))) return false;  // [rideseen]
  Ocean::Bob bob;
  float settled = std::fabs(position->y - map.water.elevation) < 0.02f ? 1.0f : 0.0f;
  // (a submarine going down leaves the waves by and by)
  const float near = std::clamp((0.5f - std::fabs(position->y - map.water.elevation)) / 0.3f, 0.0f, 1.0f);
  if (ShipMotion::Pose own; shipMotion && shipsMotion.At(id, &own)) {  // [shipmotion] (its own pose, the waves and all that pushes it in it)
    bob.rise = own.rise * near, bob.slopeX = own.slopeX * near, bob.slopeZ = own.slopeZ * near;
    settled = own.settled * near;  // (eased: nothing jumps as a submarine leaves the surface)
  } else if (!water.ocean.BobAt(position->x, position->z, std::max({size.x, size.z, 0.5f}), &bob) || (bob.rise == 0 && bob.slopeX == 0 && bob.slopeZ == 0)) {
    return false;
  }
  // [hulls] (a ship, at the water's level itself: a little down in the sea)
  const float sink = HullSink(model) * settled;
  position->y += bob.rise - sink;
  if (rode) *rode = bob;
  if (sunk) *sunk = sink;
  TiltTo(bob.slopeX, bob.slopeZ, orientation);
  return true;
}

// (turned from straight up to the normal of a surface with these slopes)
void World::TiltTo(float slopeX, float slopeZ, Quat* orientation) {
  const Vec3 n = Normalize(Vec3{-slopeX, 1, -slopeZ});
  const Vec3 axis = Cross(Vec3{0, 1, 0}, n);
  Quat tilt{axis.x, axis.y, axis.z, 1 + n.y};
  const float l = std::sqrt(tilt.x * tilt.x + tilt.y * tilt.y + tilt.z * tilt.z + tilt.w * tilt.w);
  tilt = {tilt.x / l, tilt.y / l, tilt.z / l, tilt.w / l};
  *orientation = Mul(tilt, *orientation);
}

void World::MarkOutline(const Model* model, Vec3 position, Vec3 color, bool building, uint32_t id, const StrategicIcons::Kind* kind) {
  if (!outlinesNow_ || !model || !model->ok) return;
  // (giving way to its strategic icon as that comes in, by the icons' own rule, StrategicIcons::Add)
  const float away = Length(position - view.eye);
  float icon = 0;
  if (iconsOn && kind && kind->icon >= 0) icon = icons.ComeIn(kind, position);  // ([iconzoom] as StrategicIcons::Add)
  const float radius = Length(model->boundsMax - model->boundsMin) * 0.5f * model->scale;
  meshes.MarkLast(model, outlines.Mark(color, building, id, outlines.Strength(radius, away, camera.fovY, icon)));
}

void World::Remember(const Frame& frame, const FrameUnit& u, const Vec3& color) {
  Remembered& r = remembered_[u.id];
  r.blueprint = u.blueprint, r.position = {u.position[0], u.position[1], u.position[2]}, r.color = color;
  r.orientation = {u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]};
  r.fractionComplete = u.fractionComplete, r.stamp = frameStamp_;
  r.bones.assign(frame.bones.begin() + std::min<size_t>(u.firstBone, frame.bones.size()),
                 frame.bones.begin() + std::min<size_t>(static_cast<size_t>(u.firstBone) + u.boneCount, frame.bones.size()));
  r.treads[0] = u.treads[0], r.treads[1] = u.treads[1];
  r.health = u.health, r.maxHealth = u.maxHealth;
  r.wearKept = false;
}

// [settingshold] What the focus army sees of others' buildings in a frame that is not drawn: kept, and let go of, as AddFrame does;
// and which of them are gone unseen (rememberedGone), for the minimap, which goes on meanwhile.
void World::Learn(const Frame& frame, const std::vector<Vec3>& armyColors) {
  rememberedGone.clear();
  const bool noFocus = focusArmy < 0 || std::any_of(frame.units.begin(), frame.units.end(), [](const FrameUnit& u) { return u.recon == 0xff; });
  if (noFocus || focusArmy != rememberedFor_) remembered_.clear();
  rememberedFor_ = focusArmy;
  if (noFocus) return;
  constexpr uint32_t kHere = 0xfffffffeu, kGone = 0xfffffffdu;  // (Remembered::stamp: no frame's)
  // (its wear as the last frame drawn had it: the next one drawn may come long after it was last seen, and would tell what has
  // become of it since)
  const auto keepWear = [this](uint32_t id, Remembered& r) {
    if (r.wearKept) return;
    const WearLook* w = WearOf(id);
    r.hasWear = w != nullptr;
    if (w) r.wear = *w;
    r.wearKept = true;
  };
  for (auto& r : remembered_) r.second.stamp = kGone;
  for (const FrameUnit& u : frame.units) {
    if (u.recon == 0xff || u.blueprint >= frame.blueprints->size()) continue;
    if (u.dead) {
      if (u.Seen()) remembered_.erase(u.id);
    } else if ((u.recon & 0x10) && u.Seen() && IsStructure(u.blueprint, (*frame.blueprints)[u.blueprint])) {
      Remember(frame, u, armyColors.empty() ? Vec3{0.6f, 0.6f, 0.6f} : armyColors[u.Army() % armyColors.size()]);
      Remembered& r = remembered_[u.id];
      r.stamp = kHere;
      keepWear(u.id, r);
    } else if (u.SeenBefore() && ((u.recon & 7) == 0 || IsStructure(u.blueprint, (*frame.blueprints)[u.blueprint]))) {  // (as AddFrame: an id may be another unit's by now)
      if (auto kept = remembered_.find(u.id); kept != remembered_.end()) {
        kept->second.stamp = kHere;
        keepWear(u.id, kept->second);
      }
    }
  }
  for (auto it = remembered_.begin(); it != remembered_.end();) {  // (gone, and its place seen)
    const Vec3& at = it->second.position;
    const bool gone = it->second.stamp == kGone &&
                      (!haveMap_ || !sight.On() || sight.SeenAt(at.x / static_cast<float>(map.width), at.z / static_cast<float>(map.height)));
    if (gone) {
      it = remembered_.erase(it);
      continue;
    }
    if (it->second.stamp == kGone) keepWear(it->first, it->second);
    if (const Remembered& r = it->second; r.stamp == kGone && r.fractionComplete >= 1 && r.blueprint < frame.blueprints->size() && !OutsidePlayable(at.x, at.z)) {
      const std::string& blueprint = (*frame.blueprints)[r.blueprint];
      if (!blueprint.empty()) rememberedGone.push_back({icons.ForBlueprint(models.UnitBlueprintPath(blueprint)), at, IconColor((it->first >> 20) & 0xff, r.color)});
    }
    ++it;
  }
}

// [fogwar] A structure: its blueprint's Physics.MotionType is none (RULEUMT_None, or not given); a blueprint that cannot be
// read goes by the third letter of its id, "ueb0101", the game's own way of naming structures. Asked once per kind.
bool World::IsStructure(uint32_t blueprint, const std::string& id) {
  if (blueprint >= structureKind_.size()) structureKind_.resize(static_cast<size_t>(blueprint) + 1, -1);
  int8_t& kind = structureKind_[blueprint];
  if (kind < 0) {
    BpValue bp;
    if (!id.empty() && dust.readBlueprint && dust.readBlueprint(id, &bp)) {
      const std::string motion = bp["Physics"]["MotionType"].StringOr(std::string());
      kind = motion.empty() || motion == "RULEUMT_None" ? 1 : 0;
    } else {
      kind = id.size() > 2 && (id[2] == 'b' || id[2] == 'B') ? 1 : 0;
    }
  }
  return kind == 1;
}

namespace {
// (a figure's unit by the third letter of its id, the game's own way of naming structures: "ueb0101")
bool FigureStructure(const std::string& unit) { return unit.size() > 2 && (unit[2] == 'b' || unit[2] == 'B'); }

// The edge of a cone about `along`: one of its lines, `round` (radians) from the one that points highest, by way of the right.
Vec3 ConeEdge(Vec3 along, float half, float round) {
  Vec3 side = Cross(along, Vec3{0, 1, 0});
  side = Length(side) < 1e-3f ? Vec3{1, 0, 0} : Normalize(side);
  const Vec3 up = Cross(side, along);
  return along * std::cos(half) + (up * std::cos(round) + side * std::sin(round)) * std::sin(half);
}
}  // namespace

// [unitlights] Along a line from a light: how far the ground or the water is (-1: not within `most`).
static float LandsAt(const World& world, Vec3 from, Vec3 along, float most) {
  float before = 0;
  auto over = [&](float t) {
    const Vec3 p = from + along * t;
    return p.y - world.GroundHeight(Clamp(p.x, 0, static_cast<float>(world.map.width)), Clamp(p.z, 0, static_cast<float>(world.map.height)));
  };
  if (over(0) <= 0) return 0;
  for (float t = 0.05f; before < most; before = t, t += std::max(0.05f, t * 0.02f)) {
    if (over(t) > 0) continue;
    float a = before, b = t;
    for (int i = 0; i < 12; ++i) (over((a + b) * 0.5f) > 0 ? a : b) = (a + b) * 0.5f;
    return b;
  }
  return -1;
}

std::vector<World::FigureLight> World::FigureLights(const Figure& f) {
  std::vector<FigureLight> all;
  const Model* model = models.Unit(f.unit, f.original);
  if (!model->ok) return all;
  const Quat turn{0, std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)};
  for (const ModelLight& light : model->lights) {
    FigureLight l;
    ModelBone rest{};
    rest.rotation = Quat{0, 0, 0, 1};
    if (light.bone >= 0) rest = model->bones[static_cast<size_t>(light.bone)];
    l.place = rest.position + Rotate(rest.rotation, light.place);
    Vec3 bonePlace = rest.position * model->scale;
    Quat boneTurn = rest.rotation;
    if (light.bone >= 0 && static_cast<size_t>(light.bone) < f.pose.size()) {
      const FrameBone& b = f.pose[static_cast<size_t>(light.bone)];
      bonePlace = {b.position[0], b.position[1], b.position[2]};
      boneTurn = {b.orientation[0], b.orientation[1], b.orientation[2], b.orientation[3]};
    }
    l.at = f.position + Rotate(turn, bonePlace + Rotate(boneTurn, light.place * model->scale));
    l.over = l.at.y - GroundHeight(l.at.x, l.at.z);
    l.reach = light.radius * model->scale;
    if (light.hull) {  // (as AddLamps lights it)
      l.reach *= hullReach;
      if (FigureStructure(f.unit) && hullBuildings && hullShare && hullBuildingMost > 0) l.reach = std::min(l.reach, hullBuildingMost);
    }
    if (light.cone > 0) {
      const Vec3 facing = l.facing = Normalize(Rotate(rest.rotation, light.direction));  // (seen from the unit: z ahead, -x to its right)
      l.cone = std::max(light.cone, 1.0f);
      l.turn = std::atan2(-facing.x, facing.z) * 57.29578f;
      l.tilt = std::asin(Clamp(facing.y, -1, 1)) * 57.29578f;
      l.along = Rotate(turn, Normalize(Rotate(boneTurn, light.direction)));
      const float half = l.cone * 0.5f / 57.29578f;
      l.lands = LandsAt(*this, l.at, l.along, 400);
      l.nearEdge = LandsAt(*this, l.at, ConeEdge(l.along, half, 3.14159265f), 400);
      l.farEdge = LandsAt(*this, l.at, ConeEdge(l.along, half, 0), 400);
    }
    all.push_back(l);
  }
  return all;
}

// [unitlights] Over a figure's lights: a dot where each is, an arrow along its middle, its cone's outline and the ring it makes on
// the ground (full light inside the inner ring); where it does not reach the ground, the ring hangs at the end of its reach. Drawn
// through the unit. One of eight colours each, by its place in the list (lights_get names them: MapCommands::Lights).
void World::DrawFigureLights(const Figure& f) {
  static const Vec3 colours[8] = {{1, 0.25f, 0.2f}, {1, 0.6f, 0.1f}, {1, 0.95f, 0.2f}, {0.3f, 1, 0.3f}, {0.2f, 0.95f, 1}, {0.35f, 0.5f, 1}, {0.85f, 0.4f, 1}, {1, 1, 1}};
  const Model* model = models.Unit(f.unit, f.original);
  const std::vector<FigureLight> all = FigureLights(f);
  const float night = look == Look::Modern ? std::clamp(lights.night, 0.0f, 1.0f) : 1.0f;  // (as the interface's lines)
  const float pull = Length(model->boundsMax - model->boundsMin) * model->scale + 0.5f;
  for (size_t i = 0; i < all.size(); ++i) {
    if (lightMarks.light >= 0 && static_cast<size_t>(lightMarks.light) != i) continue;
    const FigureLight& l = all[i];
    // (a beam none of whose edges meets the ground within its reach: paler, so that its cone and rings do not hide the unit)
    const bool inAir = l.cone > 0 && !(l.nearEdge >= 0 && l.nearEdge <= l.reach) && lightMarks.light < 0;
    const Vec3 full = colours[i % 8] * (night * 255);
    Vec3 c = full;
    auto packed = [](Vec3 v) { return 0xff000000u | static_cast<uint32_t>(v.z) << 16 | static_cast<uint32_t>(v.y) << 8 | static_cast<uint32_t>(v.x); };
    auto line = [&](Vec3 a, Vec3 b, float pixels) {
      const float near = std::min(pull, std::min(Length(a - view.eye), Length(b - view.eye)) * 0.49f);  // (WideLine pulls no farther than half way)
      draw.WideLine(a, b, packed(c * 0.15f), pixels + 2, near * 0.98f);
      draw.WideLine(a, b, packed(c), pixels, near);
    };
    const float dot = Length(l.at - view.eye) * std::tan(camera.fovY * 0.5f) * 0.008f;
    line(l.at - Vec3{0, dot, 0}, l.at + Vec3{0, dot, 0}, 9);
    auto ground = [&](Vec3 p) {
      p.y = std::max(p.y, GroundHeight(Clamp(p.x, 0, static_cast<float>(map.width)), Clamp(p.z, 0, static_cast<float>(map.height))) + 0.03f);
      return p;
    };
    if (l.cone <= 0) {  // (to all sides: where the ball of its reach cuts the ground; over the ground, the ball's middle)
      const float down = std::max(l.over, 0.0f);
      const bool lands = down < l.reach;
      const float r = lands ? std::sqrt(l.reach * l.reach - down * down) : l.reach;
      Vec3 before;
      for (int k = 0; k <= 64; ++k) {
        const float a = static_cast<float>(k) / 64 * 6.2831853f;
        Vec3 p{l.at.x + std::cos(a) * r, lands ? -1e9f : l.at.y, l.at.z + std::sin(a) * r};
        p = ground(p);
        if (k) line(before, p, 1.5f);
        before = p;
      }
      continue;
    }
    const bool middleLands = l.lands >= 0 && l.lands <= l.reach;
    const Vec3 tip = l.at + l.along * (middleLands ? l.lands : l.reach);
    line(l.at, tip, 3);
    Vec3 side = Cross(l.along, Normalize(view.eye - tip));
    side = Length(side) < 1e-3f ? Vec3{0, 1, 0} : Normalize(side);
    const float head = std::min(dot * 4, Length(tip - l.at) * 0.4f);
    line(tip, tip - l.along * head + side * (head * 0.45f), 3);
    line(tip, tip - l.along * head - side * (head * 0.45f), 3);
    if (inAir) c = full * 0.4f;
    for (const float share : {1.0f, 0.7f}) {  // (lights.h, AddBeam: full to seven tenths of the way out)
      const float half = l.cone * 0.5f / 57.29578f * share;
      Vec3 before;
      for (int k = 0; k <= 48; ++k) {
        const Vec3 along = ConeEdge(l.along, half, static_cast<float>(k) / 48 * 6.2831853f);
        const float lands = LandsAt(*this, l.at, along, l.reach);
        const Vec3 p = ground(l.at + along * (lands >= 0 ? std::min(lands, l.reach) : l.reach));
        if (k && !(inAir && share < 1)) line(before, p, share == 1 && !inAir ? 2.5f : 1.0f);
        if (share == 1 && k < 48 && k % (inAir ? 12 : 6) == 0) line(l.at, p, 1.0f);
        before = p;
      }
    }
  }
}

// [plasma] A unit's ball of plasma where its bone is now (none where the script has hidden that bone).
void World::AddPlasma(const Model* model, Vec3 position, const Quat& orientation, const Pose& pose, uint32_t id) {
  const Model::Plasma& p = model->plasma;
  if (look != Look::Modern || p.bone < 0 || static_cast<size_t>(p.bone) >= model->bones.size()) return;
  const ModelBone& rest = model->bones[static_cast<size_t>(p.bone)];
  bool hidden = false;
  auto posed = [&](const FrameBone* bones, uint32_t count, Vec3* at, Quat* turn) {
    *at = rest.position * model->scale;
    *turn = rest.rotation;
    for (uint32_t i = 0; bones && i < count; ++i)
      if (bones[i].bone == static_cast<uint32_t>(p.bone)) {
        *at = {bones[i].position[0], bones[i].position[1], bones[i].position[2]};
        *turn = {bones[i].orientation[0], bones[i].orientation[1], bones[i].orientation[2], bones[i].orientation[3]};
        hidden = bones[i].hidden;
        return;
      }
  };
  Vec3 a, b;
  Quat qa, qb;
  posed(pose.next, pose.nextCount, &b, &qb);
  posed(pose.now, pose.nowCount, &a, &qa);
  if (hidden) return;
  PlasmaBalls::Ball ball;
  ball.at = position + Rotate(orientation, Lerp(a, b, pose.blend) + Rotate(Nlerp(qa, qb, pose.blend), p.place * model->scale));
  ball.radius = p.radius, ball.color = p.color, ball.edge = p.edge, ball.strength = p.strength, ball.speed = p.speed;
  ball.turn = static_cast<float>(id % 97u) * 1.7f;
  plasma.Add(ball);
}

void World::AddLamps(const Model* model, Vec3 position, const Quat& orientation, const Pose* pose, const Vec3* armyColor, uint32_t id,
                     bool structure) {
  if (lampsOn_ <= 0 || !model || model->lights.empty()) return;
  // (only near what the camera looks at: a lamp lights a few units of ground; cinecam: a cinematic camera sees far
  // over the ground from low down, its lamps are those round its eye)
  const float lampReach = camera.cinematic ? 300.0f : camera.distance * 2 + 80;
  const float lampAway = camera.cinematic ? Length(position - camera.Eye()) : Length(position - camera.target);
  if (lampAway > lampReach) return;
  // [nightlight] (steadyLamps: faded out over the last tenth of that reach, not cut at it, so that zooming does not
  // switch lamps on and off where the view reaches past it)
  const float byReach = steadyLamps ? std::clamp((lampReach - lampAway) / (0.1f * lampReach), 0.0f, 1.0f) : 1.0f;
  // with many units lit, each lights only the first of its lamps (a list has the lamps that matter
  // most first): about 6,000 lights in all, by the number of units of the frame before
  ++lampUnits_;
  size_t most = static_cast<size_t>(std::clamp(6000 / std::max(lampUnitsBefore_, 1), 3, 16));
  // [nightlight] (steadyLamps: by the units of the frames before eased, and the last lamp lit by the share of it left,
  // so that the lamps a unit lights do not step as units come and go)
  float mostLit = std::clamp(6000.0f / std::max(lampUnitsSmooth_, 1.0f), 3.0f, 16.0f);
  // [lampbudget] (lampsNearFirst) a unit near what the camera looks at all of them (16 at most), whatever the zoom
  if (lampsNearFirst) {
    const float t = std::clamp((lampAway - lampReach / 6) / (0.4f * lampReach - lampReach / 6), 0.0f, 1.0f);
    const float nearShare = 1 - t * t * (3 - 2 * t);
    mostLit += (16 - mostLit) * nearShare;
    most = std::max(most, static_cast<size_t>(std::lround(mostLit)));
  }
  size_t lit = 0;
  uint64_t taken[16];
  bool takenBeam[16];
  size_t takenCount = 0;
  const size_t pendingFrom = pendingLamps_.size();
  const uint32_t pendingUnit = ++pendingUnits_;
  bool litBefore = false;  // (steadyLamps: one of its lamps was lit the frame before)
  // [buildingglow] a structure's glow and lamps by their own rule, while the glow is toned down (hullShare)
  const bool buildingRule = structure && hullBuildings && hullShare;
  // [headcolour] the head lamps' colour when it is not the file's: the faction's (the unit's own hull glow's colour in
  // its file, deepened as light: the UEF's (0.27, 0.61, 1.0) to about (0.06, 0.34, 1.0)) or the army's
  Vec3 headColour;
  bool headGiven = false;
  if (headLampColour == 1) {
    for (const ModelLight& l : model->lights)
      if (l.hull) {
        headColour = {std::pow(std::max(l.color.x, 0.0f), 2.2f), std::pow(std::max(l.color.y, 0.0f), 2.2f), std::pow(std::max(l.color.z, 0.0f), 2.2f)};
        headGiven = true;
        break;
      }
  } else if (headLampColour == 2 && armyColor) {
    headColour = {std::pow(std::max(armyColor->x, 0.0f), 2.2f), std::pow(std::max(armyColor->y, 0.0f), 2.2f), std::pow(std::max(armyColor->z, 0.0f), 2.2f)};
    headGiven = true;
  }
  if (headGiven) headColour = headColour * (1 / std::max({headColour.x, headColour.y, headColour.z, 0.05f}));
  for (const ModelLight& light : model->lights) {
    const uint64_t lampKey = id ? (static_cast<uint64_t>(id) << 8 | static_cast<uint64_t>(&light - model->lights.data())) + 1 : 0;
    // (a lamp on a part the script has hidden is not there: a commander's upgrade not bought yet. [lamps hidden] One on
    // no bone rides on the unit itself, its first bone: gone with it where the script has hidden that - a commander
    // before it warps in, and the invisible helper FAF's drones carry (ZXA0003, HideBone(0) on the drone's own mesh at
    // its own scale: the drone's lamps lit a second time, a little above it, Chris's snapshot test of 25 October))
    if (pose) {
      const uint32_t on = light.bone >= 0 ? static_cast<uint32_t>(light.bone) : 0;
      bool hidden = false;
      for (size_t i = 0; pose->now && i < pose->nowCount; ++i)
        if (pose->now[i].bone == on) {
          hidden = pose->now[i].hidden;
          break;
        }
      if (hidden) continue;
    }
    if (lampAlone_ >= 0 && &light - model->lights.data() != lampAlone_) continue;  // [unitlights]
    const size_t index = lit++;
    if (steadyLamps ? mostLit - static_cast<float>(index) <= 0 : index >= most) break;
    const float byMost = steadyLamps ? std::min(mostLit - static_cast<float>(index), 1.0f) : 1.0f;
    if (light.head && headLampStrength <= 0) continue;  // [headstrength] (it keeps its place in the count: the unit's others stay as they are)
    Vec3 bonePlace{0, 0, 0};
    Quat boneTurn;
    if (light.bone >= 0) {
      const ModelBone& rest = model->bones[static_cast<size_t>(light.bone)];
      auto posed = [&](const FrameBone* bones, uint32_t count, Vec3* p, Quat* q) {
        *p = rest.position * model->scale;
        *q = rest.rotation;
        for (uint32_t i = 0; bones && i < count; ++i)
          if (bones[i].bone == static_cast<uint32_t>(light.bone)) {
            *p = {bones[i].position[0], bones[i].position[1], bones[i].position[2]};
            *q = {bones[i].orientation[0], bones[i].orientation[1], bones[i].orientation[2], bones[i].orientation[3]};
            return;
          }
      };
      Vec3 pa, pb;
      Quat qa, qb;
      posed(pose ? pose->now : nullptr, pose ? pose->nowCount : 0, &pa, &qa);
      posed(pose ? pose->next : nullptr, pose ? pose->nextCount : 0, &pb, &qb);
      const float blend = pose ? pose->blend : 0;
      bonePlace = Lerp(pa, pb, blend);
      boneTurn = Nlerp(qa, qb, blend);
    }
    const Vec3 at = position + Rotate(orientation, bonePlace + Rotate(boneTurn, light.place * model->scale));
    // where units stand close together not every lamp is lit: a small square of ground takes three
    // beams and two other lamps (more would only pile light on light, and a pixel looks at 48 at most)
    // ([nightlight] steadyLamps: decided once every lamp is in, FlushLamps)
    if (!steadyLamps) {
      const uint64_t square = (static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(std::floor(at.x / 2.5f)))) << 32) |
                              static_cast<uint32_t>(static_cast<int32_t>(std::floor(at.z / 2.5f)));
      // (by the units before this one: a unit's own lamps do not cut each other. Beams are counted by
      // the UNITS that shine one into the square, not by the beams: the first unit there keeps all
      // its beams, the next three one each, so that in a crowd every unit has its cone and none a
      // whole column goes dark because one engineer's three beams filled the square)
      const uint32_t* found = lampSquares_.Find(square);
      const uint32_t count = found ? *found : 0;
      const uint32_t beamUnits = count & 0xffffu, others = count >> 16;
      if (light.cone > 0) {
        if (beamUnits >= 4) continue;
        bool ownHere = false;
        for (size_t i = 0; i < takenCount; ++i) ownHere = ownHere || (takenBeam[i] && taken[i] == square);
        if (beamUnits >= 1 && ownHere) continue;
      } else if (others >= 2) {
        continue;
      }
      if (takenCount < 16) {
        taken[takenCount] = square;
        takenBeam[takenCount++] = light.cone > 0;
      }
    }
    float on = lampsOn_ * light.strength * 0.5f;  // (1 in the list: a strong lamp to an eye opened for the night)
    if (model->machinery && id) on *= machinery.LampScale(id, static_cast<size_t>(&light - model->lights.data()));  // [machinery] (its pulse)
    if (light.blink > 0 && lampAlone_ < 0) {  // (each lamp on its own beat, by where it is)
      const float beat = time_ / light.blink + position.x * 0.37f + position.z * 0.53f;
      if (beat - std::floor(beat) > 0.5f) on *= 0.12f;
    }
    // the unit's own glow: in its army's colour (as light, its strongest part 1), so that one sees
    // at night whose it is
    Vec3 tint = light.color;
    if (light.hull && armyColor && lampsTeamColour) {
      tint = {std::pow(std::max(armyColor->x, 0.0f), 2.2f), std::pow(std::max(armyColor->y, 0.0f), 2.2f), std::pow(std::max(armyColor->z, 0.0f), 2.2f)};
      // (a fifth weaker than at first: Chris, 2026-10-13, "the red glow which is the army color is a bit strong")
      tint = tint * (0.8f / std::max({tint.x, tint.y, tint.z, 0.05f}));
    } else if (light.hull && !lampsTeamColour) {
      // ([lampcolour] its faction's own: its file's colour, deepened (raised to the 2.5th: the UEF's (0.27, 0.61, 1.0) to about
      // (0.04, 0.29, 1.0), a blue with more green than red, which on reddish-brown soil reads blue, not violet) and 2.4 at its
      // strongest - blue on the ground's browns shows far less than the army's red does (the interface's checks in a night
      // game: as the file has it, lavender-white; at the 1.6th, still violet))
      const Vec3 c = light.color;
      tint = Vec3{std::pow(std::max(c.x, 0.0f), 2.5f), std::pow(std::max(c.y, 0.0f), 2.5f), std::pow(std::max(c.z, 0.0f), 2.5f)};
      tint = tint * (2.4f / std::max({tint.x, tint.y, tint.z, 0.05f}));
    }
    if (light.head && headGiven) {  // [headcolour]
      // (as strong as the file's lamp at its strongest part, a fifth of the file's colour kept so that it still reads as
      // a lamp; and the eye's share made up by the root of what it lost, at most 2.5 times: a pure blue is a twelfth
      // as bright to the eye as the file's white)
      const Vec3 file = light.color;
      const float most = std::max({file.x, file.y, file.z, 0.05f});
      const Vec3 mixed = headColour * (0.8f * most) + file * 0.2f;
      const float eyeFile = 0.2126f * file.x + 0.7152f * file.y + 0.0722f * file.z;
      const float eyeNow = std::max(0.2126f * mixed.x + 0.7152f * mixed.y + 0.0722f * mixed.z, 1e-3f);
      tint = mixed * std::clamp(std::sqrt(eyeFile / eyeNow), 1.0f, 2.5f);
    }
    if (light.head) on *= std::min(headLampStrength, 2.0f);  // [headstrength]
    float lampRadius = light.radius * model->scale;
    float lampAir = 1;
    if (light.hull) {  // [hullglow]
      // ([buildingglow] a structure's: stronger, up to what hullGlow 1 gives, and no farther than hullBuildingMost)
      on *= buildingRule ? std::min(hullGlow * hullBuildingGlow, std::max(hullGlow, 1.0f)) : hullGlow;
      lampRadius *= hullReach;
      if (buildingRule && hullBuildingMost > 0) lampRadius = std::min(lampRadius, hullBuildingMost);
      lampAir = hullAir;
      // (hullEvenColours: an army's colour as bright as light whatever its hue - the red the glow was set by, 0.2 of the
      // sun's light to the eye at the most; a yellow's 0.74 lowered to about 0.33, a green's 0.6 to 0.3, an orange's 0.31
      // to 0.24: not all the way, a strong red looks brighter than its light says)
      const float eye = 0.2126f * tint.x + 0.7152f * tint.y + 0.0722f * tint.z;
      if (hullEvenColours && armyColor && lampsTeamColour && eye > 0.2f) tint = tint * std::pow(0.2f / eye, 0.6f);
    } else if (buildingRule) {
      on *= hullBuildingLamps;  // [buildingglow] (its beacons, strips and windows: lights on it)
    }
    if (light.cone > 0) {
      const Vec3 along = Rotate(orientation, Rotate(boneTurn, light.direction));
      // (MOHO64_DEBUG_LAMPS=<part of a bone's name>, or 1: the first beams whose lamp rides on such a bone, with what turned them,
      // to find a lamp that shines the wrong way in a game)
      if (debugLamps_ && light.bone >= 0 && debugLampsTold_ < 3100 &&
          (debugLamps_[0] == '1' || model->bones[static_cast<size_t>(light.bone)].name.find(debugLamps_) != std::string::npos)) {
        const ModelBone& rest = model->bones[static_cast<size_t>(light.bone)];
        // (the first hundred whatever they say; after that only a bone turned away from its rest,
        // so that a rare wrong pose is still caught late in a long game)
        const float same = std::fabs(rest.rotation.x * boneTurn.x + rest.rotation.y * boneTurn.y + rest.rotation.z * boneTurn.z + rest.rotation.w * boneTurn.w);
        if (debugLampsTold_ < 100 || same <= 0.995f) {
          ++debugLampsTold_;
          const Vec3 forward = Rotate(orientation, Vec3{0, 0, 1});
          fprintf(stderr, "render: lamp on %s of a model with %zu bones: rest %.2f %.2f %.2f %.2f, turned %.2f %.2f %.2f %.2f (%s), beam %.2f %.2f %.2f, the unit faces %.2f %.2f %.2f\n",
                  rest.name.c_str(), model->bones.size(), rest.rotation.x, rest.rotation.y, rest.rotation.z, rest.rotation.w, boneTurn.x, boneTurn.y, boneTurn.z, boneTurn.w,
                  pose ? "posed" : "at rest", along.x, along.y, along.z, forward.x, forward.y, forward.z);
        }
      }
      // (the unit itself does not shadow its lamps' beams: it is named by the middle of the ball its
      // model lies in, as the mesh renderer counts it)
      const Vec3 middle = position + Rotate(orientation, (model->boundsMin + model->boundsMax) * (0.5f * model->scale));
      // the beam in the air: faint in clear night air, plainer in rain, snow and fog
      const float air = 0.03f + 0.16f * fog + 0.08f * rain + 0.09f * snow;
      const float reach = light.radius * model->scale * 0.75f;
      const float wide = std::tan(std::min(light.cone, 120.0f) * 0.5f * 0.45f * 3.14159265f / 180) * reach;  // (its bright middle only)
      if (steadyLamps) {  // [nightlight] (lit by FlushLamps)
        PendingLamp l;
        l.at = at, l.color = tint * on, l.along = along, l.middle = middle, l.origin = position;
        l.radius = light.radius * model->scale, l.cone = light.cone, l.glow = light.glow;
        l.shaftThick = 0.03f * model->scale, l.shaftWide = wide, l.shaftReach = reach, l.shaftAir = air;
        l.weight = byReach * byMost, l.key = lampKey, l.unit = pendingUnit, l.beam = true;
        pendingLamps_.push_back(l);
      } else {
        lights.AddBeam(at, light.radius * model->scale, tint * on, along, light.cone, light.glow, &middle, &position, lampKey);
        shafts.Add(at, at + along * reach, 0.03f * model->scale, wide, tint * (on * air));
        NightNote(lampKey, 1);
      }
    } else if (steadyLamps) {  // [nightlight] (lit by FlushLamps)
      PendingLamp l;
      l.at = at, l.color = tint * on, l.origin = position, l.radius = lampRadius;
      l.weight = byReach * byMost, l.key = lampKey, l.unit = pendingUnit;
      l.hull = light.hull, l.air = lampAir;  // [hullglow]
      l.building = buildingRule;             // [buildingglow]
      pendingLamps_.push_back(l);
    } else {
      lights.Add(at, lampRadius, tint * on, &position, lampAir);  // (the unit does not shadow its own lamps: rays)
      NightNote(lampKey, 1);
    }
    if (steadyLamps && lampKey) {
      const LampLevel* level = lampLevels_.Find(lampKey);
      litBefore = litBefore || (level && lampStamp_ - level->seen <= 1 && level->level > 0.5f);
    }
  }
  if (steadyLamps) {  // [nightlight] (the crowded squares' order: a building's lamps first, then those lit before)
    for (size_t i = pendingFrom; i < pendingLamps_.size(); ++i) {
      PendingLamp& l = pendingLamps_[i];
      l.order = structure ? 2 : litBefore ? 1 : 0;
      l.square = (static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(std::floor(l.at.x / 2.5f)))) << 32) |
                 static_cast<uint32_t>(static_cast<int32_t>(std::floor(l.at.z / 2.5f)));
    }
  }
  for (size_t i = 0; i < takenCount; ++i) {
    // (a beam's square is counted once for the unit, however many of its beams lie in it)
    bool counted = false;
    for (size_t k = 0; takenBeam[i] && k < i; ++k) counted = counted || (takenBeam[k] && taken[k] == taken[i]);
    if (!counted) *lampSquares_.Make(taken[i]).first += takenBeam[i] ? 1u : 0x10000u;
  }
}

// [nightlight] (steadyLamps) The lamps AddLamps placed this frame, lit once all are in: the crowded squares' rule (as
// AddLamps has it without steadyLamps) taken in an order that does not hang on the order the units came in - a building's
// lamps first, then the lamps of units that were lit the frame before, then by the unit's number - and each lamp's level
// moved toward on or off over a quarter of a second, so that a lamp that rule (an engineer driving past a factory), the
// reach round the camera or the most a unit lights switches fades instead of popping. A lamp seen for the first time
// starts as the rule has it (a unit just built lights at once, as before).
void World::FlushLamps() {
  if (steadyLamps) {
    // (a side picture with its own time - the minimap's ground at time 0 - moves no lamp's level and leaves the game's
    // clock alone: the game's next frame would step by the whole way back from it)
    const bool aside = sidePicture && !extraView;
    const float step = aside ? 0.0f : lampClock_ < 0 ? 1.0f : std::clamp(static_cast<float>(time_ - lampClock_), 0.0f, 0.1f) * 4.0f;
    if (!aside) lampClock_ = time_;
    ++lampStamp_;
    // (the order as one number a lamp, sorted by itself: the squares' order from 2 down, then the unit's number - 0 for
    // none, 33 bits at the most - then the lamp's place in the list, which stands for the call of AddLamps it came from
    // too: each call's lamps lie together, later calls' after them)
    lampOrder_.resize(pendingLamps_.size());
    for (size_t i = 0; i < pendingLamps_.size(); ++i) {
      const PendingLamp& l = pendingLamps_[i];
      lampOrder_[i] = static_cast<uint64_t>(2 - l.order) << 62 | (l.key >> 8) << 29 | i;
    }
    std::sort(lampOrder_.begin(), lampOrder_.end());
    std::vector<uint8_t>& allowed = lampAllowed_;
    AllowLamps(pendingLamps_, lampOrder_, &lampSquares_, &allowed);
    std::vector<float>& hullShares = lampShares_;
    hullShares.clear();
    if (hullShare) ShareHullGlows(allowed, &hullShares);  // [hullglow]
    for (size_t i = 0; i < pendingLamps_.size(); ++i) {
      const PendingLamp& l = pendingLamps_[i];
      const float target = allowed[i] ? 1.0f : 0.0f;
      float level = target;
      LampLevel* lamp = nullptr;
      if (l.key) {
        auto [at, made] = lampLevels_.Make(l.key);
        LampLevel& kept = *at;
        if (!made && lampStamp_ - kept.seen > 2) kept = LampLevel{}, made = true;  // (gone since: as if never seen)
        if (made) kept.level = target;
        else kept.level = kept.level < target ? std::min(kept.level + step, target) : std::max(kept.level - step, target);
        kept.seen = lampStamp_;
        level = kept.level;
        lamp = at;
      }
      const float shown = level * l.weight;
      NightNote(l.key, shown);
      if (shown <= 0.001f) continue;
      if (l.beam) {
        lights.AddBeam(l.at, l.radius, l.color * shown, l.along, l.cone, l.glow, &l.middle, &l.origin, l.key);
        shafts.Add(l.at, l.at + l.along * l.shaftReach, l.shaftThick, l.shaftWide, l.color * (shown * l.shaftAir));
      } else {
        float shared = hullShares.empty() ? 1.0f : hullShares[i];  // [hullglow]
        // [glowsteady] (Chris's third test, 2026-11-05: "the orange light on the ground" by every factory "flickers around a lot
        // ... like 10 factories all flashing at once", "a pulsating mist"; Unit Glow at Night off stopped it) the share eased as
        // the lamp's level is, over a quarter of a second, not set afresh each frame
        if (lamp) {
          float& s = lamp->share;
          s = s < 0 ? shared : s < shared ? std::min(s + step, shared) : std::max(s - step, shared);
          shared = s;
        }
        lights.Add(l.at, l.radius, l.color * (shown * shared), &l.origin, l.air);
      }
    }
    // (what was not asked for this frame nor the one before is let go: its unit gone, or beyond the reach. Where it is
    // looked up it counts as gone at once; its room is given back every 64 frames)
    if (lampStamp_ % 64 == 0) lampLevels_.Keep([&](const LampLevel& l) { return lampStamp_ - l.seen <= 1; });
    pendingLamps_.clear();
  }
  // (MOHO64_DEBUG_NIGHTLIGHT)
  if (debugNight_) {
    for (const auto& [key, shown] : nightShown_) {
      const auto before = nightShownBefore_.find(key);
      if (std::fabs(shown - (before == nightShownBefore_.end() ? 0.0f : before->second)) > 0.25f) ++nightPops_;
    }
    for (const auto& [key, shown] : nightShownBefore_)
      if (shown > 0.25f && !nightShown_.count(key)) ++nightPops_;
    nightLamps_ += static_cast<int>(nightShown_.size());
    nightSwaps_ += lights.shadowSwaps;
    nightLeftOut_ += lights.leftOut;
    std::swap(nightShown_, nightShownBefore_);
    nightShown_.clear();
    if (++nightFrames_ == 60) {
      fprintf(stderr, "render: [nightlight] 60 frames: %d lamps a frame, %d popped, %d lamp shadow maps handed to another, %d lights a frame left out of crowded squares, %d merged in the last; at most %d things on the ground clearing plants (4096 kept)\n",
              nightLamps_ / 60, nightPops_, nightSwaps_, nightLeftOut_ / 60, lights.merged, nightDiscs_);
      nightDiscs_ = 0;
      nightFrames_ =nightPops_ = nightSwaps_ = nightLeftOut_ = nightLamps_ = 0;
    }
  }
}

// [hullglow] (hullShare) Each lamp's share where hull glows lie over each other (GlowShares; 1 for all others): of the glows
// lit this frame, by the crowded squares' rule (`allowed`) and their weight. Empty with fewer than two of them.
void World::ShareHullGlows(const std::vector<uint8_t>& allowed, std::vector<float>* shares) {
  shares->clear();
  glowShares_.glows.clear();
  for (size_t i = 0; i < pendingLamps_.size(); ++i) {
    const PendingLamp& l = pendingLamps_[i];
    if (!l.hull || !allowed[i] || !(l.weight > 0) || !(l.radius > 0)) continue;
    glowShares_.glows.push_back({l.at.x, l.at.z, l.radius, l.weight, l.building, static_cast<uint32_t>(i)});
  }
  if (!glowShares_.Work(std::clamp(hullBuildingShare, 0.0f, 1.0f), &glowsShare_)) return;
  shares->assign(pendingLamps_.size(), 1.0f);
  for (size_t k = 0; k < glowsShare_.size(); ++k) (*shares)[glowShares_.glows[k].lamp] = glowsShare_[k];
}

// [snow ground] The map's props as the snow's shelter sees them (snow_ground.h), made the first time they are wanted: each
// prop's footprint (its model's widest across, a tree's crown) and its height over the ground; nothing lower than a quarter
// of a world unit, nor the streams' ribbons.
gfx::Texture World::SnowProps() {
  if (snowPropsAhead_.valid()) TakeSnowPropsAhead(true);  // [snowhitch] (being worked out ahead: waited for)
  if (snowPropsMade_ || !haveMap_) return snowProps_;
  snowPropsMade_ = true;
  const auto start = std::chrono::steady_clock::now();
  int w = 0, h = 0;
  terrain.SnowShelterSize(&w, &h);
  int trees = 0;
  const std::vector<SnowProp> list = SnowPropList(&trees);
  snowProps_ = SnowPropsRaster(device_, list, static_cast<float>(map.width), static_cast<float>(map.height), w, h, dust.wind);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  printf("render: the snow's shelter: %zu props laid (%d trees), %dx%d, %.0f ms\n", list.size(), trees, w, h, ms);
  return snowProps_;
}

// [snow ground] (the props' list SnowProps lays)
std::vector<SnowProp> World::SnowPropList(int* trees) const {
  std::vector<SnowProp> list;
  *trees = 0;
  auto lay = [&](const PlacedProp& p) {
    if (!p.model || (!p.model->lods.empty() && p.model->lods[0].stream)) return;
    const float sx = Length(Vec3{p.world.m[0][0], p.world.m[1][0], p.world.m[2][0]});
    const float sy = Length(Vec3{p.world.m[0][1], p.world.m[1][1], p.world.m[2][1]});
    const float sz = Length(Vec3{p.world.m[0][2], p.world.m[1][2], p.world.m[2][2]});
    const float height = p.model->boundsMax.y * sy;
    if (height < 0.25f) return;
    const float radius = 0.5f * std::max((p.model->boundsMax.x - p.model->boundsMin.x) * sx, (p.model->boundsMax.z - p.model->boundsMin.z) * sz);
    const bool tree = !p.model->lods.empty() && p.model->lods[0].sway > 0 && (p.model->boundsMax.y - p.model->boundsMin.y) * sy >= 1.5f;
    *trees += tree ? 1 : 0;
    list.push_back({p.world.m[0][3], p.world.m[2][3], height, tree ? radius : radius * 0.8f, tree});
  };
  for (const PlacedProp& p : props_) lay(p);
  // (and the trees the game has made of the groups a battle broke up, those that stand: the group itself is gone. Without
  // them the snow that first lies after the battle, or its shelter made again, took the ground under them for open ground.
  // In the order of their ids, so that the sums are the same whenever it is made)
  std::vector<std::pair<uint32_t, const PlacedProp*>> standing;
  for (const auto& made : madeProps_) {
    const PlacedProp& p = made.second;
    if (p.wreck || !p.model || p.model->lods.empty() || p.model->lods[0].sway <= 0) continue;
    const float up = Length(Vec3{p.world.m[0][1], p.world.m[1][1], p.world.m[2][1]});
    if (up > 0 && p.world.m[1][1] > 0.85f * up) standing.push_back({made.first, &p});
  }
  std::sort(standing.begin(), standing.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  for (const auto& s : standing) lay(*s.second);
  return list;
}

// [snowhitch] Whether snow may come in this game: falling or lying now, or the weather changing by itself in a climate whose
// spells bring snow (the cold one's; an autumn map's temperate weather draws from the autumn climate, as AdvanceWeather).
bool World::SnowAhead() const {
  if (snow > 0 || snowLying > 0 || (moment.on && moment.snowComes)) return true;
  const Climate climateNow = ClimateNow();
  return weatherAuto && ClimateSnows(climateNow);
}

// [snowhitch] (PrepareAhead, while snow may come and the snow ground is on) What the first snow made, made now, so that the
// frame it begins in makes nothing (Chris's game, 2026-10-21: "froze for around 5-10 seconds right before it began to snow";
// the viewer measured 7.7 s on a new build's pipelines: the ground's snow materials read again with the rest of its set 2.0 s,
// the marks' two snow pipelines 3.0 s, the ground's snow pipeline and its matt variant 2.5 s, the props' raster 0.2 s):
// the ground's (Terrain::PrepareSnow: its materials, pipelines, the shelter's pass and drift mask), the marks' and the pads'
// snow pipelines, and the props' raster for the shelter, worked out on a thread of its own and made into its texture when
// done. The shelter itself is still made the first frame snow lies (from the ground's heights as they are then, as before).
void World::PrepareSnow() {
  terrain.PrepareSnow();
  decals.PrepareSnowGround();
  if (decals.remasteredTarmacs) decals.tarmacs.PrepareSnow();
  if (snowPropsAhead_.valid()) {
    TakeSnowPropsAhead(false);
  } else if (!snowPropsMade_ && terrain.SnowShelterWanted()) {
    int w = 0, h = 0, trees = 0;
    terrain.SnowShelterSize(&w, &h);
    std::vector<SnowProp> list = SnowPropList(&trees);
    snowPropsTrees_ = trees;
    snowPropsCount_ = static_cast<int>(list.size());
    snowPropsStart_ = std::chrono::steady_clock::now();
    const float mapWidth = static_cast<float>(map.width), mapHeight = static_cast<float>(map.height);
    const std::array<float, 2> wind = {dust.wind[0], dust.wind[1]};
    snowPropsAhead_ = std::async(std::launch::async, [list = std::move(list), mapWidth, mapHeight, w, h, wind] {
      return SnowPropsTexels(list, mapWidth, mapHeight, w, h, wind.data(), false);  // (the frames keep the cores' jobs)
    });
  }
}

// [snowhitch] The props' raster worked out ahead made into its texture once it is done (`wait`: waited for if not yet).
void World::TakeSnowPropsAhead(bool wait) {
  if (!snowPropsAhead_.valid()) return;
  if (!wait && snowPropsAhead_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  const std::vector<uint16_t> texels = snowPropsAhead_.get();
  int w = 0, h = 0;
  terrain.SnowShelterSize(&w, &h);
  if (snowProps_) device_->Destroy(snowProps_);
  snowProps_ = SnowPropsTexture(device_, texels, w, h);
  snowPropsMade_ = true;
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - snowPropsStart_).count();
  printf("render: the snow's shelter: %d props laid (%d trees), %dx%d, %.0f ms ahead on a thread of its own\n", snowPropsCount_, snowPropsTrees_, w, h, ms);
}

// (volume explosions) An area's harm makes a blast's volume where it goes off on or near the ground or the water. Not a flak
// burst high in the air: in two M28 games on SETONS_R every anti-air shell's harm went off 6.6 to 35 units over the ground
// or the water under it, every other weapon's within 5 but for a few shells that met an aircraft. Not under the water:
// below its surface, or a torpedo's or a depth charge's at all (the game's anti-navy shots all say so in their names,
// TANAnglerTorpedo02, AANDepthCharge01, SANUallCavitationTorpedo01, ...; their harm goes off against a hull at the
// waterline, most of it within half a unit of the surface). Nor a warp-in's clearing of its spot (IsTeleportEffect), nor
// a fire burning on: a damage-over-time pulse (DefaultDamage.AreaDoTThread, a UEF bomber's napalm: ten pulses of 4 over
// 3.6 s) is told with no weapon and no shot, and a little harm; a death weapon's, also told without them, does 1000 and more.
// Nor a beam that stands ([beamarea], visuals' request 225): FAF's scripts give the Czar's an area's harm of its own every beat it
// burns (DamageType "CzarBeam"), and a ball of fire and its smoke hid the beam's foot.
bool World::AreaMakesVolume(const FrameHit& hit) const {
  if (IsTeleportEffect(hit.projectile)) return false;
  if (hit.beam || hit.damageType == "CzarBeam") return false;
  if (hit.weapon.empty() && hit.projectile.empty() && hit.amount < 50) return false;
  const float x = hit.position[0], y = hit.position[1], z = hit.position[2];
  if (y > GroundHeight(x, z) + 6) return false;
  if (haveMap_ && map.water.present && y < map.water.elevation - 0.5f) return false;
  std::string shot = hit.projectile;
  for (char& c : shot) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return shot.find("torpedo") == std::string::npos && shot.find("depthcharge") == std::string::npos;
}

Climate World::ClimateNow() const {
  if (climate != Climate::Temperate) return climate;
  if (planet.climate == "cold") return Climate::Cold;
  if (planet.climate == "dry") return Climate::Dry;
  return seasonOpen_ == Season::Autumn && planet.climate.empty() ? Climate::Autumn : climate;
}

float World::GroundHeight(float x, float z) const {
  if (!haveMap_) return 0;
  const float y = map.Height(x, z);
  return map.water.present ? std::max(y, map.water.elevation) : y;
}

// [onset] How far rain or snow falling this hard has set in (0..1): all of it from an eighth of the most. What it does at
// once - the sky's cover it brings, the ground getting wet or snowy, the mist it keeps off - grows with it from the first
// drop instead of all at once (as it falls gradually now, weather.cpp's WeatherAt); the same as before from an eighth on.
static float SetIn(float falling) { return std::clamp(falling * 8, 0.0f, 1.0f); }

// The game's weather moved on to this frame (with a time of day, the modern look): what it is by itself, and what it has
// done to surfaces by now. The time since the last frame's.
float World::AdvanceWeather(float time, double clock) {
  if (weatherAuto) {
    // [seasons] an autumn map's weather draws from the autumn climate where the host leaves it temperate
    const Climate climateNow = ClimateNow();
    const WeatherNow now = WeatherAt(weatherSeed, clock, climateNow, weatherSpell);
    cloudCover = now.clouds;
    rain = now.rain;
    snow = now.snow;
    fog = now.fog;
    if (climateNow == Climate::Autumn) fog = std::max(fog, AutumnMorningFog(weatherSeed, timeOfDay));  // [seasons] (its mornings' fog)
  }
  // (a side picture with its own time - the minimap's ground at time 0 - shows the weather as it is and moves nothing on:
  // with the clock set to its time the game's next frame took half a second of rain, snow and covered tracks in one step)
  if (sidePicture && !extraView) return 0;
  const float dt = weatherTime_ < 0 ? 0 : std::clamp(time - weatherTime_, 0.0f, 0.5f);
  weatherTime_ = time;
  wet = std::clamp(wet + dt / 15 * SetIn(rain) - dt / 120 * (1 - SetIn(rain)), 0.0f, 1.0f);  // ([onset] by how far it has set in)
  // (snow builds up over two and a half minutes of snowfall and is gone in five; while it melts,
  // the ground it leaves is wet)
  snowLying = std::clamp(snowLying + dt / 150 * SetIn(snow) - dt / 300 * (1 - SetIn(snow)), 0.0f, 1.0f);  // ([onset])
  if (snow <= 0 && snowLying > 0) wet = std::max(wet, std::min(snowLying * 3, 1.0f));
  return dt;
}

// (photomode) The picture's own moment in for this frame (Begin to the end of Render): the game's own weather first moved
// on as every frame moves it, then it and the hour kept aside.
void World::PutMomentIn(float time, double clock) {
  TakeMomentOut();  // (a Begin whose Render did not come: the game's own back first)
  momentDt_ = timeOfDay >= 0 ? AdvanceWeather(time, clock) : 0;
  gameWeather_ = {timeOfDay, cloudCover, rain, snow, fog, wet, snowLying, weatherAuto};
  timeOfDay = std::fmod(std::clamp(moment.hour, 0.0f, 24.0f), 24.0f);
  weatherAuto = false;
  cloudCover = moment.clouds;
  rain = moment.rain;
  snow = moment.snow;
  fog = moment.fog;
  wet = moment.wet;
  snowLying = moment.snowLying;
  momentShown_ = true;
}

void World::TakeMomentOut() {
  if (!momentShown_) return;
  const GameWeather& g = gameWeather_;
  timeOfDay = g.timeOfDay;
  cloudCover = g.cloudCover;
  rain = g.rain;
  snow = g.snow;
  fog = g.fog;
  wet = g.wet;
  snowLying = g.snowLying;
  weatherAuto = g.weatherAuto;
  momentShown_ = false;
}

// [oldmarks] (world.h)
void World::LayOldMarks() {
  size_t laid = 0;
  const bool hot = decals.hotMetal;
  decals.hotMetal = false;  // (the map's own scorches are no fresh marks)
  const bool ours = decals.remastered;
  decals.remastered = false;  // (the game's pictures, as the map's others are laid in Open: the frame before may have had the remastered effects on)
  for (const size_t i : oldMarks_) {
    if (i >= map.decals.size()) continue;
    const MapDecal& d = map.decals[i];
    Vec3 centre = d.position;
    centre.y = map.Height(Clamp(centre.x, 0, static_cast<float>(map.width)), Clamp(centre.z, 0, static_cast<float>(map.height)));
    const float heading = d.rotation.y * oldMarksTurn_, cutoff = d.cutoffLod * oldMarksRange_;
    if (!(d.type == 2 ? decals.AddNormal(d.textures[0], centre, d.scale.x, d.scale.z, heading, cutoff)
                      : decals.Add(d.textures[0], centre, d.scale.x, d.scale.z, heading, cutoff)))
      continue;
    if (d.nearCutoffLod > 0) decals.SetNearCutoff(decals.LastAdded(), d.nearCutoffLod * oldMarksRange_);
    decals.SetLookOnly(decals.LastAdded(), 1);
    ++laid;
  }
  decals.hotMetal = hot;
  decals.remastered = ours;
  decals.AfterMapsOwn(laid);
  if (!oldMarks_.empty()) printf("render: %zu more of the map's own decals laid for the original look\n", laid);
  oldMarks_.clear();
}

void World::Begin(const Camera& cam, int width, int height, float time, double clock) {
  CpuTimes::Part("light, sky, weather set");
  decals.originalLook = look == Look::Original;  // [oldmarks]
  if (decals.originalLook && !oldMarks_.empty()) LayOldMarks();
  {  // [ownlight] (a photo's moment has an hour always: PutMomentIn)
    const bool ownLight = timeOfDay < 0 && !(moment.on && look == Look::Modern);
    if (waterColoursOwn_.given) water.colours = ownLight ? waterColoursOwn_ : waterColoursMap_;
    for (int k = 0; k < 3; ++k) terrain.groundTimes[k] = ownLight ? groundTimesOwn_[k] : 1.0f;
  }
  // [hazeamt] the player's amount of haze and mist this frame (World::hazeMist; the modern look's)
  const float hazeAmount = look == Look::Modern ? std::clamp(hazeMist, 0.0f, 2.0f) : 1.0f;
  air.amount = sunlight.amount = distantLand.hazeAmount = hazeAmount;
  particles.remastered = ribbons.remastered = decals.remastered = effectsLook == EffectsLook::Remastered;
  particles.aeonGold = ribbons.aeonGold = meshes.aeonTint > 0.5f;
  particles.aeonBuild = ribbons.aeonBuild = aeonBuild && remasteredBuild && look == Look::Modern;  // [aeonbuild]
  particles.aeonDomes = energyShields && energy.aeonDomes && look == Look::Modern;
  particles.cardFade = look == Look::Modern ? cardFade : 0;  // [cardfade]
  particles.cardRound = cardRound;  // [cardround]
  effects.warpInColours = warpInColours && look == Look::Modern && effectsLook == EffectsLook::Remastered;  // [warpin]
  effects.keepLastingStale = effectsKeepLasting;  // [stalelast]
  effects.unitEmitters = unitEmitters;  // [unitfx]
  decals.battleScars = battleScars;
  decals.SetSettleScars(settledScars);  // [settled]
  decals.SetModernRelief(markRelief && look == Look::Modern);  // [scars]
  // hot metal (hot_metal.h): this frame's, the modern look's only; the marks laid from now on glow while fresh
  hotOn_ = hotMetal && look == Look::Modern;
  decals.hotMetal = hotOn_;
  decals.heat = &heat;
  if (hotOn_ && !sidePicture && !extraView) heat.Begin(clock);  // [views] (a view besides the first: the first's glows kept)
  particles.quality = effectsQuality;
  camera = cam;
  const Camera& placing = Placing();  // (photomode: a photo's tile places as the whole photo; else the camera itself)
  // [machinery] once a view, before any of its units are posed (a game's in AddFrame, the viewer's placed units, the stand's)
  machinery.Begin(clock, !extraView && !sidePicture, placing.Eye(), placing.fovY, extraView);
  {  // [decalfade] the decals' fade, measured from the camera the picture is placed by (decals.h, Decals::Lod)
    Vec3 right, up, back;
    placing.Axes(&right, &up, &back);
    decals.fadeFraction = decalFadeFraction;
    decals.lod.eye = placing.Eye();
    decals.lod.forward = back * -1.0f;
    decals.lod.widthPerDepth = 2 * std::tan(placing.fovY * 0.5f) * static_cast<float>(width) / static_cast<float>(std::max(height, 1));
    decals.lod.scale = placing.lodScale > 0 ? placing.lodScale : 1.0f;
  }
  time_ = time;
  clock_ = clock;
  barAnchors.clear();
  if (heightsRestored_) {  // [restart] (RestartGame: the ground's heights as the map was opened, drawn so; within a frame)
    heightsRestored_ = false;
    // ([terraform] with the file's heights: the stored normals back to the file's, or after a lost device changed anew)
    terrain.HeightsChanged(0, 0, map.width, map.height, FileHeights());
    lights.GroundChanged(0, 0, static_cast<float>(map.width), static_cast<float>(map.height));  // [lightshade]
  }
  if (!heightsSet_.empty()) {  // [sculpt]
    for (const HeightRect& d : heightsSet_) {
      terrain.HeightsChanged(d.x0, d.z0, d.x1, d.z1, FileHeights());
      lights.GroundChanged(static_cast<float>(d.x0), static_cast<float>(d.z0), static_cast<float>(d.x1), static_cast<float>(d.z1));
    }
    heightsSet_.clear();
    grass.SetHeights(map.heights, map.width, map.height, map.heightScale, map.water.present ? map.water.elevation : -1e9f);
    raysGround_ = false, ceilingOf_ = 0;  // (the ray scene's ground made again)
  }
  if (!paintSet_.Empty()) {  // [paint]
    terrain.MasksChanged(painted_, paintSet_);
    coverA_ = coverB_ = {};  // (where the plants grow: asked for again)
    paintSet_ = {};
  }
  // (the scene at a share of the screen's size when FSR brings it up; what is measured on the
  // screen - icons, bars, the points the interface asks about - at the screen's own)
  screenWidth_ = width;
  screenHeight_ = height;
  const float share = photo && !warmAtShare ? 1.0f : std::clamp(upscale, 0.25f, 1.0f);  // (cinecam: a photo at its own size)
  const int sceneWidth = share < 0.999f ? std::max(16, static_cast<int>(std::lround(static_cast<float>(width) * share))) : width;
  const int sceneHeight = share < 0.999f ? std::max(16, static_cast<int>(std::lround(static_cast<float>(height) * share))) : height;
  view = View::Make(camera, sceneWidth, sceneHeight, time);
  if (photoTiled) {  // [fxcutoff] (a photo's tile: effects cut off as the whole photo's, as its decals fade; not by the tile's narrower view)
    Vec3 right, up;
    placing.Axes(&right, &up, &view.cameraBack);
    view.widthPerDepth = decals.lod.widthPerDepth;
  }
  if (upscaleLod && sceneHeight < height) view.lodPixels = static_cast<float>(height) / static_cast<float>(sceneHeight);  // [uplod]
  // the temporal upscaler (FSR 3): its shaders made the first time it is asked for
  temporalNow_ = false;
  if (temporalUpscale && !sidePicture && !photo && gSceneSamples == 1 && motionView <= 0) {
    if (fsr3State_ == 0) {
      std::string error;
      fsr3State_ = fsr3.Init(&error) ? 1 : -1;
      if (fsr3State_ < 0) fprintf(stderr, "render: FSR 3 cannot be used (%s); FSR 1 stays\n", error.c_str()), fsr3Why_ = error;  // ([cardlog])
    }
    temporalNow_ = fsr3State_ > 0;
  }
  // frame generation: its passes made the first time it is asked for, the device asked to call MakeBetween at
  // each frame's end (or no longer); on for this frame where the device draws the window into its own picture
  // (cinecam: a photo's frame makes none and keeps none, and leaves the device as it is)
  if (photo) {
    framegenNow_ = framegenReady_ = false;
  } else if (extraView) {  // [views] (frame generation is the first view's: what it keeps of this frame stays)
    framegenNow_ = false;
  } else if (!sidePicture) {
    const bool wanted = frameGeneration && gSceneSamples == 1 && motionView <= 0;
    if (wanted && framegenState_ == 0) {
      std::string error;
      framegenState_ = framegen.Init(&error) ? 1 : -1;
      if (framegenState_ < 0) fprintf(stderr, "render: FSR 3 frame generation cannot be used (%s)\n", error.c_str()), framegenWhy_ = error;  // ([cardlog])
    }
    const bool ask = wanted && framegenState_ > 0;
    if (ask != framegenAsked_) {
      if (ask && !device_->SetFrameGeneration([this] { return MakeBetween(); })) {
        fprintf(stderr, "render: this device cannot show frames made between; frame generation is off\n");
        framegenState_ = -1;
        framegenWhy_ = "this device cannot show frames made between";  // [cardlog]
      }
      if (!ask) device_->SetFrameGeneration({});
      framegenAsked_ = ask && framegenState_ > 0;
    }
    framegenNow_ = framegenAsked_ && device_->FrameGenerating() && device_->WindowPicture();
    framegenReady_ = false;
  }
  if (!sidePicture && !photo && !extraView) {  // [views] (a view besides the first: the first's time between frames)
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    // ([steadyrun] steadyFrames: an automatic run's frames are a 60th of a second each, for what goes by a frame's time too)
    frameSeconds_ = !steadyFrames && lastFrameAt_ > 0 ? static_cast<float>(std::clamp(now - lastFrameAt_, 0.001, 0.25)) : 1 / 60.0f;
    lastFrameAt_ = now;
  }
  // [cloudkeep] what is kept of the frames before, by the time a frame took where it is shorter than a 60th of a second
  clouds.frameShare = air.frameShare = bounce.frameShare = screenBounce.frameShare =
      steadyFrames || photo || photoTiled ? 1.0f : std::clamp(frameSeconds_ * 60, 0.25f, 1.0f);
  // motion: the view without its jitter kept, this frame's and the frame before's; with the temporal
  // upscaler, the view shifted by this frame's jitter
  const bool moving = (motionOn || motionView > 0 || temporalNow_ || framegenNow_) && gSceneSamples == 1 && !sidePicture && !photo;
  meshes.motion = moving;
  meshes.swayMotion = plantMotion;  // [leftover] (and what sways)
  meshes.keepLast = sidePicture || photo;
  lensSnap_ = photo;
  if (!sidePicture && !photo) {
    const Vec3 eye = camera.Eye();
    const bool jumped = cameraCut || Length(eye - lastEye_) > 0.3f * std::max(camera.distance, 10.0f);
    lensSnap_ = jumped;
    temporalCut_ = jumped || !temporalBefore_;
    framegenCut_ = jumped || !framegenBefore_;
    cameraCut = false;
    lastEye_ = eye;
    temporalBefore_ = temporalNow_;
    framegenBefore_ = framegenNow_;
  }
  if (moving) {
    float jx = 0, jy = 0;
    if (temporalNow_) Fsr3::Jitter(temporalFrame_++, sceneWidth, width, &jx, &jy);
    motion.Begin(&view, jx, jy, temporalNow_ && temporalCut_);
  }
  clouds.unjittered = screenBounce.unjittered = glow.unjittered = moving && temporalNow_ ? &motion.Now() : nullptr;  // [deepclouds] [screenlight]
  air.unjittered = moving && temporalNow_ ? &motion.Now() : nullptr;  // [airjitter] (the air's history without the jitter)
  // the light: the map's sun, in the chosen look
  ViewConstants& c = view.constants;
  const Vec3 sunDirection = haveMap_ ? Normalize(map.lighting.sunDirection) : Normalize(Vec3{0.4f, 0.8f, 0.45f});
  auto set = [](float* to, Vec3 v) {
    to[0] = v.x;
    to[1] = v.y;
    to[2] = v.z;
  };
  c.inspect[0] = static_cast<float>(inspect);
  c.groundLook[0] = puddleSunSoft ? 1.0f : 0.0f;    // [puddlesun]
  c.groundLook[1] = groundMattEye ? 1.0f : 0.0f;    // [matteye]
  c.groundLook[2] = !layerNormalsOwn ? 0.0f : layersCut && look == Look::Modern ? 2.0f : 1.0f;  // [layernormals] [layercut]
  c.groundLook[3] = groundMatt && surroundMatt ? 1.0f : 0.0f;  // [surmatt]
  std::fill(std::begin(c.snowShade), std::end(c.snowShade), 0.0f);  // [snowshade] (set with the weather, below)
  std::fill(std::begin(c.snowShadeMore), std::end(c.snowShadeMore), 0.0f);
  // wet shorelines and caustics
  if (waterDetail && look == Look::Modern && haveMap_ && map.water.present) {
    c.shore[0] = water.shoreSoak && water.soakFixed ? 2.0f : 1.0f;  // [soakfix] (2: the wet band and the soak by the map's own heights)
    c.shore[1] = map.water.elevation;
    c.shore[2] = 0.8f;
    c.shore[3] = 2.4f;
  } else {
    std::fill(std::begin(c.shore), std::end(c.shore), 0.0f);
  }
  // light through leaves (y: as much as leaves let through before, in their strongest colour)
  std::fill(std::begin(c.leaves), std::end(c.leaves), 0.0f);
  if (leafLight && look == Look::Modern) {
    c.leaves[0] = 1;
    c.leaves[1] = 0.6f;
  }
  // reflections by ray tracing (where the shaders were built for it)
  reflectNow_ = rayReflections && RayShadersOn() && look == Look::Modern && haveMap_ && !sidePicture && RaysReady();
  if (reflectNow_) {
    c.rayEffects[0] = 1;
    c.rayEffects[1] = 1000;
    c.rayEffects[2] = static_cast<float>(map.width);
    c.rayEffects[3] = static_cast<float>(map.height);
  }
  // the small lights' shadows by rays (where the shaders were built for it)
  lightRaysNow_ = rayLightShadows && RayShadersOn() && look == Look::Modern && haveMap_ && !sidePicture && RaysReady();
  lights.groupShare = lightRaysNow_ && rayLightRays <= 4 ? rayLightGroups : 0;  // [lightgroups]
  if (lightRaysNow_) {
    c.rayLights[0] = 1;
    c.rayLights[1] = static_cast<float>(std::max(rayLightRays, 1));
    c.rayLights[2] = rayLightSize;
    c.rayLights[3] = rayBeamSize;
  }
  // bounce light: its probes placed round the camera's target (their shaders made the first time it is wanted)
  bounceNow_ = bounceSoftNow_ = false;
  const bool bounceHere = (bounceLight || bounceSoft) && look == Look::Modern && haveMap_ && !sidePicture;
  const bool traced = bounceHere && bounceLight && RaysReady();
  if (bounceHere && (traced || bounceSoft)) {
    if (!bounceTried_ || bounce.Soft() == traced) {
      bounceTried_ = true;
      std::string why;
      bounceMade_ = bounce.Init(&why, !traced);
      if (!bounceMade_) fprintf(stderr, "render: bounce light cannot be used (%s)\n", why.c_str()), bounceWhy_ = why;  // ([cardlog])
    }
    if (bounceMade_) {
      // (cinecam: a cinematic camera's probes round a place forty units ahead of its eye, at the finest spacing, where
      // its target may lie in the air far off)
      const Vec3 ahead = placing.cinematic ? placing.Eye() + Vec3{-std::sin(placing.heading), 0, -std::cos(placing.heading)} * 40.0f : placing.target;
      bounce.Place(ahead, placing.cinematic ? 30.0f : placing.distance, [this](float x, float z) { return GroundHeight(x, z); }, &c);
      bounceNow_ = true;
      if (!traced) {  // [softbounce]
        const float half = bounce.spacing * 16 + 24;
        if (map.heights.size() != ceilingOf_) {  // (0 where the ground was changed)
          uint16_t most = 0;
          for (uint16_t h : map.heights) most = std::max(most, h);
          ceiling_ = static_cast<float>(most) * map.heightScale + 14;  // (the trees on the highest ground, and most buildings)
          ceilingOf_ = map.heights.size();
        }
        bounceSoftNow_ = bounceNow_ = aboveMap.Place(view, ahead.x, ahead.z, half, ceiling_);
        if (!bounceNow_) c.bounce[0] = 0;  // (no picture from above: no probes are read)
      }
    }
  }
  // [screenlight] what the frame before's screen throws (its shaders made the first time it is wanted)
  screenLightNow_ = screenLight && look == Look::Modern && haveMap_ && !sidePicture && !bounceNow_ && screenBounce.Make();
  screenBounce.Bind(&c, screenLightNow_, photo);
  // [glowlight] (not in a photo drawn as tiles: a fire lights the ground further than the tiles overlap, their edges would show)
  glowNow_ = glowLight && look == Look::Modern && haveMap_ && !sidePicture && !photoTiled && glow.Make();
  glow.daylight = timeOfDay >= 0 ? skyLight.daylight : -1.0f;  // [glowroom] (Bind asks only whether there is an hour; this frame's: before After)
  glow.Bind(&c, glowNow_, photo);
  if (haveMap_ && !sidePicture && !extraView && !photo) TellLooks();  // [cardlog] (the looks the card decides, once they are chosen)
  if (temporalNow_)  // (the temporal upscaler: textures read for the screen's size and finer)
    c.temporal[0] = std::log2(static_cast<float>(sceneWidth) / static_cast<float>(width)) + temporalMipBias;
  else if (upscaleMipBias && sceneWidth < width)  // [upmip] (FSR 1: the textures read for the window's size too)
    c.temporal[0] = std::log2(static_cast<float>(sceneWidth) / static_cast<float>(width));
  c.temporal[1] = groundAniso > 0 && look == Look::Modern ? static_cast<float>(groundAniso) : 0.0f;  // [faraniso] (the ground's taps at most)
  if (softShadows && look == Look::Modern) {  // (soft shadows: on, how the edges grow, how far casters are looked for, the widest edge)
    c.softShadows[0] = 1;
    c.softShadows[1] = sunSize;
    c.softShadows[2] = 0.8f;
    c.softShadows[3] = 1.6f;
  }
  // the world beyond the map's edge: six tenths of the map's shorter side out, then lost in the distance
  if (!extraView && !sidePicture && (!photo || kindsSeen_.empty())) StepUnits();  // [unitslive] (never between the parts of a photo)
  StepEdge();  // [edgelive] (the surround read ahead as the map opened: taken before anything of the frame looks at it)
  surroundEarly_ = false;
  c.planetWater[3] = planet.glare;  // [planet] (in the map's own light too)
  terrain.beyondReach = 0;
  terrain.beyondCopies = true;
  terrain.copiesShown = 0;
  water.ocean.outside.heights = {};  // [seastrip] (said anew below)
  water.ocean.outside.scale = 0;
  if (haveMap_ && BeyondShown()) {  // [edgelive] (in both looks)
    const bool modern = look == Look::Modern;
    // (surround) the map's own sculpted surround, with the option: looked for beside the map's file the first time
    if (SurroundShown() && !surroundTried_) OpenSurround();
    surround.blockOut = surroundBlockOut;        // (the detail look's switches)
    surround.edgeMirror = surroundEdgeMirror;    // [edgehand]
    surround.grain = surroundGrain;              // [surgrain]
    water.surf.outsideLap = SurroundShown() && surround.Usable() && !surroundBlockOut ? surroundShoreLap : 0.0f;  // [surshore] (the detail look's)
    surround.handOver = surroundHandOver;
    surround.forestFloor = surroundForestFloor;
    const bool sculpted = SurroundShown() && surround.Usable();
    // (its scenery read the first time it is wanted; where its single trees stand, for the ground's forest)
    if (sculpted && surroundScenery && !surroundSceneryTried_) ReadSurroundScenery(false);
    if (overlayOutsideWaits_ && OutsideReady()) PlaceOverlayProps();  // [props]
    const bool sceneryNow = sculpted && surroundScenery && !surroundCells_.empty();
    surround.treesFrom = sceneryNow ? surroundTrees_[0] : 0.0f;
    surround.treesTo = sceneryNow ? surroundTrees_[1] : 0.0f;
    surround.sightFrom = surroundSceneryFrom;
    surround.sightTo = surroundSceneryTo;
    // (sky) with the land far off on, farther: BeyondLand::reach; (surround) as far as the map's surround goes
    terrain.beyondReach = BeyondReachOf(sculpted);
    distantLand.copiesReach = sculpted ? 0 : terrain.beyondReach;  // [dryring]
    if (!modern && beyondLand && !sidePicture) {  // [edgelive] (made for the player's "Look" changed in the match)
      distantLand.Ready(device_, terrain.beyondReach);
      device_->BeginLaterPipelines();  // (no loading screen waits for it)
      distantLand.PreparePipelines(device_);
      device_->EndLaterPipelines();
    }
    terrain.beyondCopies = !sculpted;
    if (sculpted && surround.Heights()) {  // [seastrip] (the sea's own ground past the edge: Ocean::Outside)
      water.ocean.outside.heights = surround.Heights();
      water.ocean.outside.scale = surround.HeightUnit();
      const float grid[4] = {surround.Origin()[0], surround.Origin()[1], 1 / surround.Step(), 1 / static_cast<float>(surround.Samples())};
      std::copy(grid, grid + 4, water.ocean.outside.grid);
      if (!water.ocean.outside.at) water.ocean.outside.at = [this](float x, float z) { return surround.HeightAt(x, z); };
      horizon.land.heights = surround.Heights();  // [fogland] (the fog banks end at the land that is there: Horizon::Land)
      horizon.land.scale = surround.HeightUnit();
      std::copy(grid, grid + 4, horizon.land.grid);
      if (!horizon.land.at) horizon.land.at = water.ocean.outside.at;
    } else {
      horizon.land.heights = {};
      horizon.land.scale = 0;
    }
    c.beyond[0] = static_cast<float>(map.width);
    c.beyond[1] = static_cast<float>(map.height);
    c.beyond[2] = 1 / terrain.beyondReach;
    // (the land for a look changed in the match taken up here, not first when it is drawn: the haze goes with it)
    if (modern && beyondLand && !sidePicture && !distantLand.mayWait) distantLand.Ready(device_, terrain.beyondReach);
    const bool dryRing = modern && beyondLand && !sculpted && !sidePicture && distantLand.OverCopies(terrain.beyondReach);
    terrain.copiesShown = dryRing ? distantLand.CopiesTo(terrain.beyondReach) : 0;
    c.beyond[3] = beyondHaze && !dryRing ? 0.78f : -0.78f;  // (negative: no haze but at the far end, lighting.h)
    if (!modern) c.beyond[3] = std::copysign(std::pow(0.78f, 1 / 2.2f), c.beyond[3]);  // [edgelive] (the original look's colours are the screen's: as dim to the eye)
    // (cinecam) a cinematic camera low over the land sees that world go over into the horizon's own haze, as far land
    // and sea do, not greyed (view.h, BeyondGrey): from up high the grey sets the map apart; from low down it would lie
    // as a grey band under the bright horizon
    if (camera.cinematic) c.skyExtra[3] = 1;
    const bool soft = beyondLand || softEdge;
    if (soft) distantLand.SetView(&c);  // (beyondland) the soft edge (beyond_land.h)
    if (soft && (!beyondLand || !modern)) c.beyondSea[0] = 0;  // [softedge] (the edge alone: the far sea belongs to the far land)
    if (water.colours.given && !water.colours.NearSeaBlue()) c.beyondSea[0] = 0;  // [mapwater] (the far sea is a dark blue: the horizon's haze in its place, but for a map whose own is as dark)
    // [edgeband] past a sculpted surround's edge the dimming comes in over a short band (surroundEdgeBand), so that
    // where units cannot go reads from the game's height: over the soft edge's own 60 units nothing told the two apart
    if (soft && sculpted && surroundEdgeBand > 0) c.beyondLand[1] = std::max(surroundEdgeBand, 0.01f);
    // [edgesea] the water's surface over a band of its own (never narrower than the land's)
    if (soft && sculpted && surroundEdgeBandWater > 0) c.beyondMore[0] = std::max(surroundEdgeBandWater, c.beyondLand[1]);
    if (soft && !sculpted && stockEdgeBandWater > 0 && surroundEdgeBandWater > 0 && map.water.present)  // [stockedge]
      c.beyondMore[0] = std::max(std::min(stockEdgeBandWater * static_cast<float>(std::max(map.width, map.height)), terrain.beyondReach * 0.8f), c.beyondLand[1]);
    if (sculpted) c.beyondMore[1] = std::clamp(surroundFarForm, 0.0f, 1.0f);  // [farform]
  }
  // [finemetal] (on every map and without one, the land beyond the map on or off: it is the units' own; until 12-10 it
  // was set only inside the block above, so --map-ends or no map turned it off)
  c.beyondMore[2] = look == Look::Modern ? std::clamp(unitFineMetal, 0.0f, 2.0f) : 0.0f;
  c.beyondMore[3] = look == Look::Modern && (slopeRelief || terrain.groundLook.side) ? 1.0f : 0.0f;  // [sloperelief]
  set(c.sunDirection, sunDirection);
  set(c.sunColor, haveMap_ ? map.lighting.sunColor : Vec3{1, 1, 1});
  set(c.sunAmbience, haveMap_ ? map.lighting.sunAmbience : Vec3{0.2f, 0.2f, 0.2f});
  set(c.shadowFill, haveMap_ ? map.lighting.shadowFill : Vec3{0.3f, 0.3f, 0.4f});
  c.lightMultiplier = haveMap_ ? map.lighting.multiplier : 1;
  c.look = look == Look::Modern ? 1.0f : 0.0f;
  c.modern[0] = sun;
  c.modern[1] = sky;
  c.modern[2] = exposure;
  c.modern[3] = reflection;
  lampsOn_ = 0;
  lights.night = 1;
  shafts.Begin();
  wakes.Begin(wakesRemade && look == Look::Modern);  // [wakes]
  {  // ripples on the water (their pipelines made the first frame they are on, not at the game's first splash)
    const bool ripplesOn = waterRipples && look == Look::Modern && haveMap_ && map.water.present;
    if (!extraView) water.ripples.Begin(clock_, ripplesOn, sidePicture);  // [views] (moved on once a frame, by the first view)
    if (!sidePicture) water.ClearAfloat();  // [floatfoam] (what floats listed anew for each view, AddFrame; a side picture drawn
                                            // without its own AddFrame keeps the frame's)
    water.ownEdgeBand = surroundEdgeBandWater > 0;  // [edgesea] (built into the water's pipelines: Water::KeepVariants)
    if (haveMap_ && !sidePicture && !photoTiled) {  // [lean]
      terrain.lean = LeanSettings() && !leanRefused_;
      water.lean = !terrain.lean ? 0 : waterDetail || waterFxMirror ? 1 : 2;
    }
    if (!LeanSettings()) leanRefused_ = false;
    if (look == Look::Modern && haveMap_ && !sidePicture && !photoTiled) water.KeepLooks();  // [lookswap]
    if (look == Look::Modern) water.drawn = {oceanWaves, surf, winterWater && snowLying > 0, waterDetail, oceanLift};  // [firstwater] (before the Prepares, here and below)
    if (ripplesOn) water.PrepareRipples();
    // (winter water's pipeline made while the option is on, before the first snow needs it)
    if (winterWater && look == Look::Modern && haveMap_ && map.water.present) water.PrepareWinter(ripplesOn);
  }
  lampUnitsBefore_ = lampUnits_;
  lampUnits_ = 0;
  // [nightlight] (steadyLamps: the units counted eased over some twenty frames; the frame's lamps placed anew)
  lampUnitsSmooth_ = lampUnitsSmooth_ <= 0 ? static_cast<float>(lampUnitsBefore_) : lampUnitsSmooth_ + (static_cast<float>(lampUnitsBefore_) - lampUnitsSmooth_) * 0.05f;
  pendingLamps_.clear();
  pendingUnits_ = 0;
  if (moving_.size() > 60000) moving_.clear();  // (entity ids pile up over a long game)
  lampSquares_.Clear();
  // (volume explosions, volume_blasts.h: on in the modern look; while on they hear of every flash a script makes)
  volumesOn_ = volumeExplosions && look == Look::Modern && haveMap_;
  particles.volumesOn = volumesOn_;
  if (volumesOn_ != static_cast<bool>(lights.onFlash)) {
    if (volumesOn_) {
      lights.onFlash = [this](const std::string& ramp, Vec3 at, float size, double born, float seconds, const FlashFrom& from) {
        volumes.Offer(ramp, at, size, born, seconds, from);
      };
      // (VolumeReplaces = "inside": the emitters a volume covers, taken back as it is born, or not started under it)
      volumes.onBorn = [this](Vec3 at, float radius, double born) { particles.VolumeBorn(at, radius, born, volumes.insideSeconds); };
      particles.volumeCovers = [this](Vec3 at, double when) { return volumes.Covers(at, when); };
    } else {
      lights.onFlash = nullptr;
      volumes.onBorn = nullptr;
      particles.volumeCovers = nullptr;
      volumes.Clear();
    }
  }
  // a time of day: the computed sky's light in place of the map's (modern look)
  Vec3 lightDirection = sunDirection;
  // (photomode) a moment of the picture's own: this frame's hour and weather, the game's own moved on and kept aside
  if (moment.on && look == Look::Modern) PutMomentIn(time, clock);
  // [seasons] an autumn map's weather draws from the autumn climate where the host leaves it temperate (AdvanceWeather)
  const Climate climateNow = ClimateNow();
  if (timeOfDay >= 0 && look == Look::Modern) {
    // the weather: what it is by itself, its clouds, and what it has done to surfaces by now
    float flash = 0;
    uint32_t stroke = 0;
    // (photomode: with a moment, PutMomentIn moved it on; [forceweather] under a forced weather the tracks go on being covered)
    const float dt = momentShown_ ? (moment.live ? momentDt_ : 0.0f) : AdvanceWeather(time, clock);
    // ([planetair] a planet's lightning without rain: as a storm's of that strength, a stroke every 22 s to a minute and a half)
    flash = LightningAt(weatherSeed, clock, planetWeather && planet.dryLightning > 0 ? std::max(rain, 0.7f + 0.3f * planet.dryLightning) : rain, &stroke);
    // (the tracks in it: falling snow covers them again in about a minute and a half of heavy fall)
    tracksCovering_ = snow > 0 ? dt * snow / 90 : 0;
    decals.snowLying = snowLying;
    decals.snowing = snow;
    const float cover = std::max({cloudCover, SetIn(rain) * (0.8f + 0.2f * rain), SetIn(snow) * (0.75f + 0.2f * snow), fog * 0.6f});  // ([onset])
    skyLight = planet.Sky(timeOfDay, cover, skyTables && look == Look::Modern, planetWeather);
    // [setonsastra] (a private study of SETONS_R, with her light on that map: setonsAstraLight) sky fill on backlit slopes, less haze,
    // a lower fog
    const bool setonsAir = setonsAstraLight && look == Look::Modern && astra_misc::IsSetonsR(terrain.mapPath);
    if (setonsAir) {
      // Help a backlit slope keep its detail at both ends of the day.
      const float angle=std::clamp((.46f-skyLight.body.y)/.30f,0.f,1.f);
      const float rim=angle*angle*(3.f-2.f*angle)*(1.f-skyLight.night);
      const float greyDay=std::clamp((cover-.33f)*3.f,0.f,1.f)*(1.f-skyLight.night);
      const float fill=(.34f*rim+.14f*greyDay)*(1.f-.78f*SetIn(snow));
      skyLight.zenith=skyLight.zenith*(1.f+fill);
      skyLight.horizon=skyLight.horizon*(1.f+.32f*fill);
      skyLight.grey*=1.f+.55f*fill;
    }
    // [stormcells] (Chris, 2026-11-06: "lets do separate tall towers") a storm's sky dark of itself, slate grey, the sun's
    // glow round it dimmed: with the 3D clouds' cells standing apart, what shows between them is a storm's sky, not a fair one
    if (stormCells && volumetricClouds) {
      const float t = std::clamp((rain - 0.6f) / 0.35f, 0.0f, 1.0f), s = t * t * (3 - 2 * t);
      if (s > 0) {
        auto slate = [&](Vec3 v, float dark) {
          const float b = (v.x + v.y + v.z) / 3;
          const Vec3 grey = Vec3{0.92f, 0.95f, 1.0f} * b;
          return (v * (1 - 0.9f * s) + grey * (0.9f * s)) * (1 - dark * s);
        };
        skyLight.zenith = slate(skyLight.zenith, 0.55f);
        skyLight.horizon = slate(skyLight.horizon, 0.35f);
        // (the sky drawn behind the 3D clouds: toward the same grey, overhead's and the horizon's between)
        skyLight.storm = 0.85f * s;
        const Vec3 between = (skyLight.zenith + skyLight.horizon) * 0.5f;
        skyLight.stormGrey = (between.x + between.y + between.z) / 3;
        skyLight.glow = skyLight.glow * (1 - 0.75f * s);
        // (the sky from tables: all of it the clouds' grey, darker)
        skyLight.greyShare = skyLight.greyShare + (1 - skyLight.greyShare) * s;
        skyLight.grey *= 1 - 0.45f * s;
      }
      air.storm = s;
    } else {
      air.storm = 0;
    }
    air.nightFog = std::clamp(nightFog, 0.0f, 1.0f) * skyLight.moonIn;  // [nightfog] (air.h)
    air.moonShare = starryNight ? 1 - 0.35f * skyLight.moonIn : 1.0f;  // [starry] (the moon's glow in the air softer; (dusk turn) as its light comes in)
    Vec3 bolt{0, 0, 0};
    if (flash > 0) {  // lightning: for a moment the clouds light everything (less to an eye opened for the night)
      bolt = Vec3{0.75f, 0.82f, 1.0f} * (flash * 1.1f / std::pow(skyLight.exposure, 0.6f));
      skyLight.zenith += bolt;
      skyLight.horizon += bolt * 0.6f;
    }
    lampsOn_ = std::clamp((0.30f - skyLight.daylight) / 0.18f, 0.0f, 1.0f);
    clouds.boltLight = Vec3{0, 0, 0};  // (the volumetric clouds' flash within: only while a bolt shows, below)
    if (flash > 0.02f) {
      // the bolt itself: from the clouds to the ground somewhere round what the camera looks at (the
      // place and its zigzag follow from which stroke it is, so it stands still while it flashes),
      // and its light on the ground where it strikes
      const float reach = std::max(placing.distance * 0.4f, 25.0f);  // (near enough to be in the picture most times)
      Vec3 foot = placing.target + Vec3{(WeatherDraw(weatherSeed, stroke, 71) - 0.5f) * 2 * reach, 0, (WeatherDraw(weatherSeed, stroke, 73) - 0.5f) * 2 * reach};
      foot.y = haveMap_ ? GroundHeight(foot.x, foot.z) : placing.target.y;
      const Vec3 light = Vec3{0.8f, 0.86f, 1.0f} * (flash * 22 / skyLight.exposure);
      const float top = foot.y + 150;
      const Vec3 from{foot.x + (WeatherDraw(weatherSeed, stroke, 79) - 0.5f) * 40, top, foot.z + (WeatherDraw(weatherSeed, stroke, 83) - 0.5f) * 40};
      // (the volumetric clouds lit from within where the bolt leaves them, a little up in the layer)
      clouds.boltAt = Vec3{from.x, clouds.Underside(camera.Eye().y) + clouds.Thick() * 0.3f, from.z};  // (cloudzoom: where the march has the layer)
      clouds.boltReach = clouds.Thick() * 0.9f;
      clouds.boltLight = Vec3{0.8f, 0.86f, 1.0f} * (flash * 8 / skyLight.exposure);
      // [finebolt] a fine one, broken into ever smaller steps, its branches thinning out and fading: a planet's dry lightning
      // and a storm's (Chris, 2026-12-07: "Yes, storms too")
      {
        uint32_t draw = 1000;
        auto some = [&] { return WeatherDraw(weatherSeed, stroke, ++draw) - 0.5f; };
        // (a way from a to b, broken at its middle `times` times over; drawn from `width` to `tip` of it, its light to `end`)
        // (`fade`: the share of it over which it comes out of the haze, thin and faint at first)
        auto come = [](float s, float fade) {
          const float t = fade > 0 ? std::clamp(s / fade, 0.0f, 1.0f) : 1.0f;
          return t * t * (3 - 2 * t);
        };
        auto way = [&](Vec3 a, Vec3 b, int times, float bend, float width, float tip, float bright, float end, float fade = 0) {
          std::vector<Vec3> at{a, b};
          for (int t = 0; t < times; ++t) {
            std::vector<Vec3> finer;
            for (size_t i = 0; i + 1 < at.size(); ++i) {
              const float far = Length(at[i + 1] - at[i]) * bend;
              finer.push_back(at[i]);
              finer.push_back((at[i] + at[i + 1]) * 0.5f + Vec3{some() * far, some() * far * 0.5f, some() * far});
            }
            finer.push_back(b);
            at = std::move(finer);
          }
          for (size_t i = 0; i + 1 < at.size(); ++i) {
            const float s = static_cast<float>(i) / static_cast<float>(at.size() - 1);
            const float in = come(s, fade);
            shafts.AddBolt(at[i], at[i + 1], width * (1 + (tip - 1) * s) * (0.35f + 0.65f * in), light * (bright * (1 + (end - 1) * s) * in));
          }
          return at;
        };
        const float thin = std::max(0.1f, placing.distance * 0.0024f), tall = top - foot.y;
        const std::vector<Vec3> main = way(from, foot, 7, 0.45f, thin * 0.67f, 0.8f, 1, 0.9f, 0.3f);
        // (its glow in the air, more in wet air: in stretches as long as it is wide, so that it keeps to the trunk from close up too)
        const size_t stretch = static_cast<size_t>(std::clamp(thin * 11, 1.0f, 8.0f));
        for (size_t i = 0; i + 1 < main.size(); i += stretch)
          shafts.AddBolt(main[i], main[std::min(i + stretch, main.size() - 1)], thin * 6, light * (0.05f * (1 + 0.8f * rain) * come(static_cast<float>(i + stretch / 2) / static_cast<float>(main.size()), 0.45f)));
        for (size_t i = 30; i + 12 < main.size(); i += 6 + static_cast<size_t>((some() + 0.5f) * 14)) {
          const float turn = some() * 6.2832f, long_ = std::min(tall * (0.10f + 0.22f * (some() + 0.5f)), (main[i].y - foot.y) * 0.8f);  // (its ends stay over the ground)
          const Vec3 tip = main[i] + Vec3{std::cos(turn) * long_ * 0.8f, -long_ * 0.8f, std::sin(turn) * long_ * 0.8f};
          const std::vector<Vec3> branch = way(main[i], tip, 5, 0.42f, thin * 0.6f, 0.4f, 0.4f, 0.05f);
          const float off = turn + some() * 2.4f;
          way(branch[14], branch[14] + Vec3{std::cos(off) * long_ * 0.35f, -long_ * 0.3f, std::sin(off) * long_ * 0.35f}, 4, 0.42f, thin * 0.4f, 0.4f, 0.2f, 0.03f);
        }
      }
      lights.Add(foot + Vec3{0, 3, 0}, 60.0f, Vec3{0.8f, 0.86f, 1.0f} * (flash * 6 / skyLight.exposure));
    }
    // (volume explosions) a nuke's flash lights the sky and everything under it for a moment, as lightning does, and
    // the clouds over it from within (to an eye opened for the night less than lightning: lit as by lightning's measure,
    // the whole night picture went white)
    if (volumesOn_ && !sidePicture) {
      const Vec3 nuke = volumes.SkyFlash(clock) * (1 / std::pow(skyLight.exposure, 0.9f));
      skyLight.zenith += nuke;
      skyLight.horizon += nuke * 0.6f;
      bolt += nuke;
      Vec3 at, glow;
      float reach = 0;
      if (clouds.boltLight.x + clouds.boltLight.y + clouds.boltLight.z <= 0 && volumes.CloudFlash(clock, &at, &reach, &glow)) {
        clouds.boltAt = Vec3{at.x, std::max(clouds.base, camera.Eye().y + 40) + clouds.Thick() * 0.15f, at.z};
        clouds.boltReach = reach;
        clouds.boltLight = glow * (1 / skyLight.exposure);
      }
    }
    c.falling[0] = rain;
    c.falling[1] = snow;
    c.falling[2] = flash;
    // the game's glowing effects and their flashes of light were made for the day's exposure
    c.falling[3] = std::pow(1 / skyLight.exposure, 0.65f);
    lights.night = c.falling[3];
    c.weather[0] = wet;
    c.weather[1] = snowLying;
    // (rain and snow thicken the air a little; the air never hides all of a far thing, or the
    // whole map seen from high up would be gone)
    // [weather] (Chris's snapshot test, 2026-10-25: "Foggy weather: too heavy, the map hard to see, odd light. Wanted: toned
    // down and low, near the ground, not the whole map") With the low fog (World::lowFog), fog past the quarter the rain's and
    // snow's murk brings (a storm's, a snowfall's, an overcast day's: those as they were) goes mostly into a layer that hugs
    // the ground and the water, the mist's (below: deeper than the mist, thickest over the water and in the hollows, thin
    // over the hills), and only a little of it into the air all over: from far up the map shows through it.
    const float fogLow = lowFog ? std::max(fog - 0.25f, 0.0f) / 0.75f : 0.0f;
    // [mistpatch] (World::mistPatches) a thick fog leaves only a little in the air all over (at full fog a tenth, not 0.36:
    // from the game's camera the ground next to it showed through a third to two fifths of grey, Chris's second test,
    // 2026-11-04, measured on his pictures); what there is of it lies in the layer's patches. A storm's and an overcast day's
    // murk (fog up to a quarter) as before.
    const bool patches = lowFog && mistPatches;
    const float fogAll = !lowFog ? fog
                         : patches ? std::min(fog, 0.25f) * (1 - 0.6f * fogLow)
                                   : std::min(fog, 0.25f) + 0.15f * std::max(fog - 0.25f, 0.0f);
    c.weather[2] = 0.0035f * fogAll + 0.0007f * rain + 0.0010f * snow;
    c.weather[3] = 0.55f + 0.3f * fogAll;
    if (planetWeather && planet.smoke + planet.ash > 0) {  // [planetair] (a thin haze with the ash)
      c.weather[2] += 0.0008f * planet.smoke + 0.0004f * planet.ash;
    }
    for (int i = 0; i < 3; ++i) c.planetWater[i] = planet.water[i] - 1;  // [planet] (as made: 0)
    distantLand.thickAir = c.weather[2];  // (beyondland: the weather's own, before a cinematic camera's least)
    // (cinecam) a cinematic camera low over the land sees far toward the horizon: some of the air's haze then, even
    // in clear weather, so that the distance lies back as it does outdoors
    if (camera.cinematic) c.weather[2] = std::max(c.weather[2], cinematicHaze * hazeAmount);  // ([hazeamt])
    // the mist on low ground
    mistNow = mist;
    planetMist_ = planetSteam_ = 0;
    if (mistNow < 0) {
      auto rise = [](float from, float to, float h) {
        const float t = std::clamp((h - from) / (to - from), 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
      };
      // by the hour: a third of it lies from nine in the evening, half of it from half past five
      // to seven, and the morning has burnt it off by half past nine ([mist1107] Chris, 2026-11-07, the mini trailer's dawn:
      // "the morning mist might be a bit too strong I think we should halve it": its peak was all of it)
      const float h = timeOfDay;
      const float byHour = h < 12 ? (0.3f + 0.2f * rise(4, 5.5f, h)) * (1 - rise(7, 9.5f, h)) : 0.3f * rise(19, 21, h);
      // ([seasons] more in autumn)
      // ([hazeamt] the hour's and the wet ground's by the player's amount; the fog's is the weather's)
      if (setonsAir)  // [setonsastra] (less of the hour's haze)
        mistNow = .63f * byHour * (climateNow == Climate::Dry ? 0.25f : climateNow == Climate::Autumn ? 1.3f : 1.0f) * hazeAmount + 0.5f * (lowFog ? std::min(fog, 0.25f) : fog) + 0.4f * wet * (1 - SetIn(rain)) * hazeAmount;
      else
        mistNow = byHour * (climateNow == Climate::Dry ? 0.25f : climateNow == Climate::Autumn ? 1.3f : 1.0f) * hazeAmount + 0.5f * (lowFog ? std::min(fog, 0.25f) : fog) + 0.4f * wet * (1 - SetIn(rain)) * hazeAmount;  // ([onset]; [weather] the low fog's below)
      if (planetWeather) {  // [planetair] (a little of it in the air all over; the most of it drawn where it lies, planet_air.h)
        mistNow += 0.4f * planet.mist * byHour;
        planetMist_ = planet.mist * std::min(byHour * 2, 1.0f) * (1 - 0.7f * SetIn(rain));
        planetSteam_ = planet.steam * std::clamp(wet * 1.6f - 0.3f, 0.0f, 1.0f) * (1 - SetIn(rain)) * (1 - SetIn(snow));
      }
      mistNow = std::clamp(mistNow * (1 - 0.5f * rain), 0.0f, 1.0f) * (1 - SetIn(snow));
    } else if (hazeAmount != 1) {
      mistNow = std::min(mistNow * hazeAmount, std::max(mistNow, 1.0f));  // ([hazeamt] a set amount of mist too)
    }
    // [weather] the low fog in the mist's layer: up to 0.75 mists more, the layer half as deep again at its thickest (it
    // fills the hollows and leaves the hilltops). ([fog1103] Chris's big test, 2026-11-02: "Fog makes everything hard to see should
    // be more low to the ground but visible": the game's low camera looked along it through the ground's units; was 1.2
    // mists, three times as deep, hiding at most 0.8: now lower, thinner, at most 0.45)
    const float fogLayer = fogLow * 0.75f * (1 - SetIn(snow));
    if (haveMap_ && mistNow + fogLayer > 0) {
      // (seen straight down through all of it at its floor, in the middle of a bank, full mist hides a third)
      const float depth = mistDepth_ * (1 + 0.5f * fogLow);
      c.mist[0] = 0.23f * (mistNow + fogLayer) / depth;
      if(setonsAir && mist<0) c.mist[0] *= 1.f - .30f*fogLow;  // [setonsastra]
      c.mist[1] = mistFloor_;
      c.mist[2] = 1 / depth;
      c.mist[3] = 0.6f - 0.15f * fogLow;  // ([fog1103] the low fog hides less of what is in it, not more)
      c.mistMore[0] = 0.75f * fogLayer / (mistNow + fogLayer);  // (the low fog's share of the layer: its banks more even)
      if (patches) {  // [mistpatch] (as thick as the fog is, the layer in its patches alone, a morning's mist with it: view.h, MistPatches)
        c.mistMore[1] = fogLow;
        c.mistMore[2] = std::clamp(mistClear, 0.05f, 0.95f);
      }
    }
    c.mistMore[3] = look == Look::Modern ? std::clamp(unitDetail, 0.0f, 2.0f) : 0.0f;  // [detail]
    {  // [stormcells] (section 99: sun pockets that show) in a storm the sun 1.4 times as strong where it gets through the
       // cover (the cover's shadows, made 0.9 of it below, keep it off the rest: the storm as dark overall)
      const float t = stormCells && volumetricClouds ? std::clamp((rain - 0.6f) / 0.35f, 0.0f, 1.0f) : 0.0f;
      stormSunNow_ = t * t * (3 - 2 * t);
      SkyLight lit = skyLight;
      lit.color = lit.color * (1 + 0.4f * stormSunNow_);
      SetSky(lit, &c);
      // [cloudpace] (cloudFarPace) from high up the clouds drift faster, so that they are seen to move; the way they went more is
      // added up frame by frame, so nothing jumps as the camera zooms, and stands still with the view's clock. Everything that
      // reads where the clouds are (skyClouds: they, their shadows on ground and sea) goes with it.
      if (!sidePicture && !extraView && !photo) {
        const float went = std::clamp(c.time - cloudRunAt_, 0.0f, 0.25f);
        cloudRunAt_ = c.time;
        const float t = std::clamp((camera.Eye().y - 400.0f) / 800.0f, 0.0f, 1.0f), high = t * t * (3 - 2 * t);
        const float own = std::hypot(0.25f, 0.11f);  // (SetSky's own pace, units a second)
        cloudRun_ += went * high * std::max(cloudFarPace / own - 1, 0.0f);
        if (cloudFarPace > own) cloudRunShape_ += went * high * 0.012f;
      }
      c.skyClouds[1] += 0.25f * cloudRun_;
      c.skyClouds[2] += 0.11f * cloudRun_;
      c.skyClouds[3] += cloudRunShape_;
    }
    if (skyTables && look == Look::Modern) {  // the sky from tables: what reads the computed sky reads its view (view.h, ComputedSky)
      c.skyTable[0] = 1;
      c.skyTable[1] = skyLight.greyShare;
      c.skyTable[2] = skyLight.grey;
      c.skyTable[3] = skyLight.faint;
      c.skyExtra[0] = bolt.x;
      c.skyExtra[1] = bolt.y;
      c.skyExtra[2] = bolt.z;
    }
    lightDirection = skyLight.direction;
    // [snowshade] (World::snowShade) the shade on lying snow: as much of it as the sky is overcast (none under a half-clouded
    // sky, all of it from some nine tenths: a snowfall's), by day only (the sun's weak light through the clouds is the sun's,
    // not the moon's), and only while snow lies (lighting.h then takes it on each surface as snow lies there)
    if (snowShade && haveMap_ && snowLying > 0 && !skyLight.moon) {
      const float overcast = std::clamp((cover - 0.5f) / 0.35f, 0.0f, 1.0f);
      const float shade = overcast * overcast * (3 - 2 * overcast) * std::clamp(skyLight.daylight * 4, 0.0f, 1.0f);
      if (shade > 0) {
        c.snowShade[0] = shade;
        c.snowShade[1] = std::clamp(snowShadeTune[0], 0.0f, 1.0f);
        c.snowShade[2] = std::clamp(snowShadeTune[1], 0.0f, 1.0f);
        c.snowShade[3] = std::clamp(snowShadeTune[2], 0.0f, 1.0f);
        c.snowShadeMore[0] = std::clamp(snowShadeTune[3], 0.0f, 2.0f);
        c.snowShadeMore[1] = std::clamp(snowShadeTune[4], 0.0f, 1.0f);
        c.snowShadeMore[2] = std::clamp(snowShadeTune[5], 1.0f, 30.0f);
        c.snowShadeMore[3] = std::clamp(snowShadeTune[6], 0.0f, 1.0f);
      }
    }
    // winter water (winter_water.h): the water goes over to its winter look with the lying snow, half of the way while
    // a third of a covering lies and all of it by two thirds; back again as it thaws
    if (winterWater && haveMap_ && map.water.present && snowLying > 0) {
      const float t = std::clamp(snowLying / 0.65f, 0.0f, 1.0f);
      c.winterWater[0] = std::max(t * t * (3 - 2 * t), 1e-4f);
      c.winterWater[1] = map.water.elevation;
      c.winterWater[2] = static_cast<float>(map.width);
      c.winterWater[3] = static_cast<float>(map.height);
    }
  }
  {  // [sunlight] drifting cloud shadows and the light shafts' low band (sunlight.h), by the sky and the weather just reckoned
    const bool day = timeOfDay >= 0 && look == Look::Modern && haveMap_;
    // ([mistpatch] in a thick fog the low band's haze and the haze under the clouds thicken by a quarter of it, World::mistPatches:
    // the fog lies in the mist's layer's patches; over all the ground they were the most of the grey close to the camera)
    sunlight.cloudMix = volumetricClouds ? clouds.mix : 0.0f;  // [cloudmix2]
    sunlight.Begin(&view, day && driftingShadows, day && lightShafts && volumetricFog && !sidePicture, placing, mistNow, wet,
                   lowFog && mistPatches ? 0.25f * fog : fog,
                   static_cast<float>(map.width), static_cast<float>(map.height), terrain.HeightUnit(),
                   map.water.present ? map.water.elevation : -1e9f);
    if(day && setonsAstraLight && astra_misc::IsSetonsR(terrain.mapPath)){  // [setonsastra] (a private study of SETONS_R)
      // Reduce light scattered across close cameras. Keep the distant banks.
      const float nearAir=1.f-std::clamp((placing.distance-18.f)/70.f,0.f,1.f);
      const float low=std::clamp((.48f-c.skyBody[1])/.38f,0.f,1.f);
      if(c.shaftBand[1]>0.f){
        c.shaftBand[2]*=1.f-.38f*nearAir*low;
        c.shaftBand[3]*=1.f-.26f*nearAir*low;
      }
      if(c.cloudDrift[0]>.5f)c.cloudDrift[1]*=1.f-.11f*(1.f-SetIn(snow))*(1.f-SetIn(rain));
    }
    if (stormSunNow_ > 0 && c.cloudDrift[0] > 0.5f)  // ([stormcells] the cover's shadows take more of the sun in a storm)
      c.cloudDrift[1] = c.cloudDrift[1] + (std::max(c.cloudDrift[1], 0.9f) - c.cloudDrift[1]) * stormSunNow_;
    if (timeOfDay >= 0) c.cloudDrift[3] *= skyLight.fallIn;  // (dusk turn: the sea darkens under them whatever light falls)
    // [nightsea] by night a quarter of it: the sea's darkening takes its mirror of the sky as well, and under the moon a cloud's
    // shadow on the open sea read from high up as large dark arcs, stronger than by day (Chris, 2026-12-18, SETONS_R at
    // night: "we will get complaints"). Moonlight's cloud shadows are faint.
    if (timeOfDay >= 0) c.cloudDrift[3] *= 1.0f - 0.75f * skyLight.moonIn;
    // (and the shadow itself by night 0.4 of the day's: under the moon most of the water's light is that shadow's, the arcs
    // stayed after the darkening alone was cut; the land under the moon the same)
    cloudShadeNight_ = timeOfDay >= 0 && c.cloudDrift[0] > 0.5f ? 1.0f - 0.6f * skyLight.moonIn : 1.0f;
    c.cloudDrift[1] *= cloudShadeNight_;  // (the storm's rain keeps to its cover as by day: Falling::cloudShadeNight)
  }
  if (!sidePicture && !photo && !extraView) {  // (airfix) a weather cut (World::weatherCut): the moment or the weather jumped since the window's last frame
    const bool lit = timeOfDay >= 0 && look == Look::Modern;
    const float now[7] = {lit ? timeOfDay : -1.0f, cloudCover, rain, snow, fog, wet, lit ? mistNow : 0.0f};
    bool jumped = false;
    if (lastWeatherKnown_) {
      const float hour = std::fabs(now[0] - lastWeather_[0]);
      jumped = (now[0] < 0) != (lastWeather_[0] < 0) || (now[0] >= 0 && std::min(hour, 24 - hour) > 0.5f);
      for (int i = 1; i < 7; ++i) jumped = jumped || std::fabs(now[i] - lastWeather_[i]) > 0.1f;
    }
    std::copy(std::begin(now), std::end(now), lastWeather_);
    lastWeatherKnown_ = true;
    if (weatherCuts && (weatherCut || jumped)) {
      air.Restart();
      clouds.Restart();
      screenBounce.Restart();  // [screenlight]
      if (bounceSoftNow_ || bounceSky) bounce.Restart();  // [softbounce] (as it was, a cut kept the light of before some two seconds)
      screenBounce.Bind(&c, screenLightNow_, photo);
      glow.Bind(&c, glowNow_, photo);  // [glowlight] (the block's numbers again)
    }
    weatherCut = false;
  }
  {  // movement dust (movement_dust.h): on in the modern look, with what the weather has done to the ground and the air
    dustNow_ = movementDust && look == Look::Modern && haveMap_ && !sidePicture;
    MovementDust::Weather weatherNow;
    if (timeOfDay >= 0 && look == Look::Modern)
      weatherNow = {wet, rain, snow, snowLying, cloudCover, fog, skyLight.daylight, climateNow == Climate::Cold, climateNow == Climate::Dry};
    dust.Begin(clock_, dustNow_, weatherNow, camera.Eye());
    particles.moveDust = wetMoveDust && dustNow_ ? std::max(dust.Dryness(), 0.08f) : 1.0f;  // [wetdust]
  }
  {  // [horizon] the weather on the horizon (horizon.h): what of it this frame, by the weather just reckoned
    horizonNow_ = false;
    if (horizonWeather && look == Look::Modern && haveMap_ && terrain.beyondReach > 0 && timeOfDay >= 0 && !sidePicture) {
      Horizon::Weather w;
      w.hour = timeOfDay;
      w.snowLying = snowLying;
      w.rain = rain;
      w.snow = snow;
      w.fog = fog;
      w.wet = wet;
      w.mist = mistNow;
      w.haze = hazeAmount;  // [hazeamt]
      w.fallIn = skyLight.fallIn;
      w.cloudCover = c.skyClouds[0];
      w.cold = climate == Climate::Cold;
      w.seed = weatherSeed;
      // [snowsur] (beside a sculpted surround the winter sea's floes begin far out: Horizon::iceFrom)
      horizon.iceFrom = SurroundShown() && surround.Usable() && !terrain.beyondCopies ? std::max(surroundIceFrom, 0.0f) * terrain.beyondReach : 0.0f;
      horizonNow_ = horizon.Begin(map, terrain.beyondReach, w, time, camera, view.width, view.height);
    }
  }
  {  // [surf] surf and sea spray (surf.h): the sea as rough as the weather's wind (as the trees' gusts have it: rain and
     // snow bring it, a storm most), the spray drifting with that wind; the water's surf pipelines made while it is on
    const bool surfOn = surf && look == Look::Modern && haveMap_ && map.water.present;
    surfNow_ = surfOn && !sidePicture;
    const bool weatherOn = timeOfDay >= 0 && look == Look::Modern;
    const float rough = surfRoughness >= 0 ? surfRoughness : weatherOn ? std::clamp(0.15f + 0.85f * rain + 0.3f * snow, 0.0f, 1.0f) : 0.15f;
    const float gust = 1 + 2 * rough;
    const float wind[2] = {dust.wind[0] * gust, dust.wind[1] * gust};
    water.surf.Begin(time, surfOn, sidePicture, rough, wind, camera.Eye());
    if (surfOn) water.PrepareSurf(waterRipples, winterWater, waterDetail);  // ([shore] waterDetail: the wet beach's too)
    // [shore] (wet shorelines) while the surf lays the beach's wetness (surf.h, SurfWetAt; water.cpp, WetBeach), the ground's
    // own wet band by height is narrowed to what a calm bay keeps (0.3 over the water), as much as the surf is shown
    if (c.shore[0] > 0.5) {
      const bool soaks = c.shore[0] > 1.5f;  // [flatbeach] (without the bed's soak nothing lays what the lowered band leaves out)
      c.shore[2] -= (c.shore[2] - water.surf.GroundBand(soaks)) * water.surf.WetShare();  // (0.3; [flatbeach])
      c.shore[1] -= water.surf.GroundBandLower(soaks) * water.surf.WetShare();            // (0; [flatbeach])
    }
  }
  {  // [ocean] the wind sea (ocean.h): as rough as the surf's sea (the weather's wind), the wind's way the weather's; the
     // water's ocean pipelines made while it is on
    const bool oceanOn = oceanWaves && look == Look::Modern && haveMap_ && map.water.present;
    const bool weatherOn = timeOfDay >= 0 && look == Look::Modern;
    const float rough = surfRoughness >= 0 ? surfRoughness : weatherOn ? std::clamp(0.15f + 0.85f * rain + 0.3f * snow, 0.0f, 1.0f) : 0.15f;
    if (!extraView) water.ocean.Begin(time, oceanOn, sidePicture, rough, dust.wind);  // [views] (a view besides the first: the first's sea)
    water.ocean.lift = oceanOn && oceanLift;  // [lift]
    if (!sidePicture) effects.drawnMoves = water.ocean.Riding();  // [whitecaps] (the effects on a riding hull's bones ride with it)
    effects.snowLying = weatherOn ? snowLying : 0.0f;              // [snowkick]
    if (oceanOn) water.PrepareOcean(waterRipples, winterWater, surf, waterDetail, oceanLift);
  }
  // [stream] streams as water (stream_water.h): their props left out of the models' drawing while the streams' pass draws them
  streamNow_ = streamWater && look == Look::Modern && haveMap_ && !sidePicture && streams.Any() && streams.Prepare(!photoTiled);
  meshes.divertStream = streamNow_;
  // [step2b] the still scenery picked on the card: where it pays, or every frame (and the 3D plants' draws by their lists'
  // counts with it)
  const float ownLod = sceneryLodFrom > 0 ? mapLook.sceneryLod : 0.0f;  // [scenlod] (the map's own word; from 0 up: the viewer's option)
  meshes.sceneryLod = {ownLod > 0 ? ownLod : map.props.size() >= static_cast<size_t>(std::max(sceneryLodFrom, 0)) ? std::max(sceneryLod, 0.1f) : 1.0f, sceneryLodOf};
  meshes.cardScenery = cardScenery > 0;
  meshes.cardByNeed = cardScenery == 1;
  grass.indirectModels = cardScenery > 0;
  CpuTimes::Part("sun shadows placed");
  if (haveMap_ && shadowsOn) {
    if (shadows.Size() != shadowSize || !shadows.Map()) shadows.SetSize(shadowSize);  // ([shadowagain] refused before: again after a pause)
    shadows.ground = &terrain;  // [shadowtri] (the fit's floor: the lowest ground under what may be seen, Terrain::LowestIn)
    shadows.fitCasters = shadowFit;  // [cardcost] (nothing the camera sees lies much below the ground's lowest point)
    shadows.fitFloor = terrain.Lowest() - 32;
    // [cardcost] (the far cascades kept only in the game's own frames: a frame for something else draws into the same maps)
    shadows.keepEvery = shadowKeep >= 2 && !sidePicture && !extraView && !photo && !photoTiled ? shadowKeep : 0;
    // [shadowstep] (the cascades' sizes on their ladder, kept from frame to frame: only in the game's own frames, as above)
    shadows.zoomSteps = shadowZoomSteps && !sidePicture && !extraView && !photo && !photoTiled;
    shadows.Place(placing, lightDirection, &view);
  }
  CpuTimes::Part("tracks, icons, deposits begun");

  // the tracks in lying snow: read by the ground while snow lies
  if (!extraView) tracks.Begin();  // [views] (pressed once a frame, by the first view)
  // (deep tracks in their place, when on: their field made the first time)
  // (a frame for something else, the minimap's ground: without them, the field left as it is for the game's frames)
  deepNow_ = false;
  if (deepTracks && haveMap_ && look == Look::Modern && !sidePicture) {
    if (!deepTried_) {
      deepTried_ = true;
      std::string why;
      if (!trackField.Init(&why)) fprintf(stderr, "render: deep tracks cannot be drawn (%s)\n", why.c_str());
    }
    deepNow_ = trackField.Ready();
  }
  if (!sidePicture && !extraView) {  // [views] (the field stays round the first view's camera)
    trackField.on = deepNow_;
    trackField.churnedHoles = churnedHoles;  // [churn]
    trackField.Begin(placing.target, clock);
  }
  if (!deepNow_ && haveMap_ && tracks.on && snowLying > 0 && look == Look::Modern && timeOfDay >= 0) {
    c.tracksArea[0] = tracks.InverseWidth();
    c.tracksArea[1] = tracks.InverseHeight();
    c.tracksArea[2] = 1;
  }
  terrain.tracksMap = deepNow_ ? trackField.Atlas() : tracks.Map();
  terrain.tracksField = deepNow_ ? trackField.Constants() : TrackFieldConstants{};
  terrain.parallax = groundParallax && look == Look::Modern;  // [parallax]
  // [tarmac] remastered tarmacs: the modern look with the remastered effects; their relief close by with the ground's, its
  // reach and shade; the ground's tracks; its tier
  // ([unitslive] wanted again in a running match: the game's pads drawn until all of theirs is made)
  const bool pads = TarmacsWanted() && !models.UnitsPlain();
  if (!sidePicture) {
    if (!pads) tarmacsOff_ = haveMap_ && readAhead;
    else if (tarmacsOff_ && decals.TarmacsReady()) tarmacsOff_ = false;
  }
  decals.remasteredTarmacs = pads && !tarmacsOff_;
  decals.tarmacs.parallax = terrain.parallax;
  decals.tarmacs.parallaxReach = terrain.parallaxReach;
  decals.tarmacs.parallaxShadows = terrain.parallaxShadows;
  decals.tarmacs.depth = terrain.parallaxDepth;
  decals.tarmacs.tracksMap = terrain.tracksMap;
  decals.tarmacs.field = terrain.tracksField;
  decals.tarmacs.ultra = terrain.ultraGround;
  if (terrain.mudMask != mudMask) coverA_ = coverB_ = {};  // [ground mud] (where plants grow made again: none on the mud)
  terrain.mudMask = mudMask;      // [ground mud] (the terrain draws it in the modern look only)
  terrain.rainGround = rainGround;  // [rain ground] (likewise)
  terrain.snowGround = snowGround;  // [snow ground] (likewise, while snow lies; its drifts by the wind the dust drifts with)
  terrain.mattGrazing = groundMatt;  // [leftover] (likewise)
  terrain.snowWind[0] = dust.wind[0];
  terrain.snowWind[1] = dust.wind[1];
  meshes.Begin();
  placedDraw.Begin();  // [pings] (the models of the CommandFeedback family taken this frame)
  energy.Begin();  // [energy shields]
  plasma.Begin();  // [plasma]
  // (buildfx) the remastered build look (build_effects.h): the effects list this frame's build beams while it is on, and
  // the models are drawn by their build look's shaders (made the first frame it is on); a frame for something else
  // leaves the sparks under way as they are
  buildNow_ = remasteredBuild && look == Look::Modern && effectsLook == EffectsLook::Remastered && !sidePicture;
  meshes.shieldsAdd = look == Look::Original;  // [shieldglow]
  meshes.domesNearestOnly = look == Look::Original && originalDomesNearest;  // [domecover]
  meshes.remasteredGate = remasteredGate && look == Look::Modern && effectsLook == EffectsLook::Remastered;  // [glitches]
  build.Begin(clock, buildNow_, sidePicture);
  meshes.remasteredBuild = buildNow_ && meshes.PrepareBuild();
  meshes.aeonBuild = build.aeonBuild = meshes.remasteredBuild && aeonBuild;  // [aeonbuild]
  meshes.seraBuild = build.seraBuild = effects.seraBuild = meshes.remasteredBuild && seraBuild;  // [serabuild]
  build.aeonGold = build.aeonBuild && meshes.aeonTint > 0.5f;
  if (aeonSitesTold_) aeonSites_.swap(aeonSitesNew_), aeonSitesNew_.clear(), aeonSitesTold_ = false;
  aeonFlashes_.clear();
  // (unitsfx) the real exhausts (exhausts.h): the effects hand this frame's engines' beams to them while they are on
  exhaustsNow_ = realExhausts && look == Look::Modern && !sidePicture;
  exhausts.Begin(clock, exhaustsNow_);
  exhaustsDrawn_ = exhaustsNow_ || (!toolFlames.empty() && !sidePicture);  // [flames]
  exhausts.hideBeams = !toolFlames.empty();
  if (!sidePicture)
    for (const ToolFlame& f : toolFlames) exhausts.AddOwn(f.key, f.look, f.start, f.forward, f.throttle, f.origin);
  if (!extraView) PrepareAhead();  // [hitches] ([views] once a frame)
  static const bool leanModels = [] {  // (checks) MOHO64_LEAN_MODELS=0: units and scenery by the full shaders, the ground still lean
    const char* v = std::getenv("MOHO64_LEAN_MODELS");
    return !v || std::strcmp(v, "0") != 0;
  }();
  meshes.lean = haveMap_ && !sidePicture && !photoTiled && terrain.lean && leanModels;  // [lean]
  if (!extraView) meshes.PrepareLean();
  decals.lean = haveMap_ && !sidePicture && !photoTiled && terrain.lean;  // [leanmarks]
  if (!extraView) decals.PrepareLean();
  // (icons and bars at the screen's size: the scene's view with the screen's numbers)
  screenView_ = view;
  if (temporalNow_) screenView_.SetMatrix(motion.Now()), screenView_.jitterX = screenView_.jitterY = 0;  // (icons, bars and what is picked: without the jitter)
  if (screenWidth_ != view.width || screenHeight_ != view.height) {
    screenView_.width = screenWidth_;
    screenView_.height = screenHeight_;
    screenView_.constants.viewport[0] = static_cast<float>(screenWidth_);
    screenView_.constants.viewport[1] = static_cast<float>(screenHeight_);
    screenView_.constants.viewport[2] = 1.0f / static_cast<float>(screenWidth_);
    screenView_.constants.viewport[3] = 1.0f / static_cast<float>(screenHeight_);
  }
  icons.Begin(screenView_);
  // units seen behind what hides them (hidden_outlines.h): marked as they are listed, this frame's
  outlinesNow_ = hiddenOutlines && look == Look::Modern && (!sidePicture || extraView) && (!photo || warmAll) && !camera.cinematic;  // ([session] warmAll)  // ([views] every view's)  // (cinecam: no outlines on photos or a cinematic camera, as no icons)
  outlines.Begin(screenWidth_, screenHeight_);
  // the resource deposits' icons, from where their marks on the ground are no longer drawn (cinecam: not for a
  // cinematic camera, which sees far over the ground: they would stand along the horizon)
  if (depositIcons && !camera.cinematic && !decals.Deposits().empty()) {
    // (small, as the original has them from all the way up: 8 pixels, measured in Chris's picture
    // of it; 16 while two and a half units of ground at the deposit still take that many)
    if (massIcon_[0] == -2) {
      for (int k = 0; k < 2; ++k) {
        massIcon_[k] = icons.Picture("/env/common/splats/mass_strategic.dds", k ? 16 : 8);
        hydrocarbonIcon_[k] = icons.Picture("/env/common/splats/hydrocarbon_strategic.dds", k ? 16 : 8);
      }
    }
    const float perUnit = static_cast<float>(std::max(screenHeight_, 1)) / (2 * std::tan(camera.fovY * 0.5f));  // pixels a world unit takes at distance 1
    for (const Decals::Deposit& d : decals.Deposits()) {
      if (OutsidePlayable(d.position.x, d.position.z)) continue;  // (in the dark beyond the part that can be played)
      if (sightShown && NeverSeen(d.position.x, d.position.z)) continue;
      const float away = Length(d.position - view.eye);
      const int k = 2.5f * perUnit / std::max(away, 1.0f) >= 16.0f * icons.Pixel() ? 1 : 0;
      // ([iconrules] from a view 75 wide at the deposit, both kinds, whole at once: the original's ui_ResourceLODCutoff, 0x862e68)
      if (icons.Measure(d.position) > 75 * depositIconFrom) icons.AddUnder(d.hydrocarbon ? hydrocarbonIcon_[k] : massIcon_[k], d.position, 1);
    }
  }
  lights.Begin(clock);
  pickables_.clear();
  ++pickablesStamp_;  // [pickonce]
  CpuTimes::Part("scenery listed");
  // the scenery's changes that are due by now, then the scenery
  RefreshWrecksSeen();  // [wrecksseen] (the switch or the focus army changed: what stands, judged anew)
  if (wreckPoses != wreckPosesWas_) {  // [wreckpose] (the switch changed: the posed wrecks' squares filled anew, with or without them)
    wreckPosesWas_ = wreckPoses;
    for (const auto& worn : wreckPoses_) {
      auto made = madeProps_.find(worn.first);
      if (made != madeProps_.end() && made->second.posed && made->second.cell >= 0) propCells_[static_cast<size_t>(made->second.cell)].changed = true;
    }
  }
  // [treeground] (the ground as the map opened: a building levels it in play, and the game leaves its props as they were; the
  // map tool's is the ground as sculpted)
  if (treesOnGround && haveMap_ && !legacyMap) {
    if (!meshes.landAt) {
      meshes.treesWade = map.water.present ? map.water.elevation - 0.5f : -1e9f;
      meshes.landAt = [this](float x, float z) { return TreeLandHeight(x, z); };
    }
  } else {
    meshes.landAt = nullptr;
  }
  while (!propEvents_.empty() && static_cast<double>(propEvents_.front().tick) * 0.1 <= clock + 1e-6) {
    ApplyPropEvent(propEvents_.front());
    propEvents_.pop_front();
  }
  if (plantsReact && look == Look::Modern && !sidePicture) SmoothProps(clock);  // [plants] (a felled tree falling: between beats)
  if (hotOn_ || hotBefore_) UpdateHotProps();  // (hot metal: the wrecks that have cooled go back into their groups)
  // [rockhits] rocks that answer fire: their scars eased on (once a frame); switched off, the scarred rocks go back into their
  // groups as they were
  if (!rockHits && !rocks.HeldList().empty()) {
    for (uint32_t i : rocks.HeldList())
      if (i < props_.size() && props_[i].cell >= 0) propCells_[static_cast<size_t>(props_[i].cell)].changed = true;
    rocks.Forget();
  }
  if (!sidePicture) rocksNow_ = rockHits && look == Look::Modern && haveMap_;  // (a picture for something else between: the game's frame's kept)
  if (rocksNow_ && !rocks.Made()) MakeRocks();
  if (rocksNow_ && !extraView) rocks.Update(clock_);
  // (only the squares near what the camera sees: a square counts when it, widened by the largest
  // prop's reach and by room for a shadow thrown into the picture from outside it, is in view)
  propCellsSeen = propsAdded = 0;
  pilesNow_ = blastDebris && look == Look::Modern && haveMap_ && !sidePicture;  // [debrispile] (as the debris is moved: Render)
  meshes.addingScenery = true;  // (trees and rocks: drawn before what is laid on the ground, Render)
  if (!propCells_.empty()) {
    const float margin = propReach_ + 30;
    for (int cz = 0; cz < propCellsZ_; ++cz)
      for (int cx = 0; cx < propCellsX_; ++cx) {
        PropCell& cell = propCells_[static_cast<size_t>(cz) * static_cast<size_t>(propCellsX_) + static_cast<size_t>(cx)];
        if (cell.ofMap.empty() && cell.made.empty()) continue;
        const Vec3 lo{static_cast<float>(cx) * kPropCell - margin, ranges.low - 20, static_cast<float>(cz) * kPropCell - margin};
        const Vec3 hi{static_cast<float>(cx + 1) * kPropCell + margin, ranges.high + 60, static_cast<float>(cz + 1) * kPropCell + margin};
        if (!view.BoxVisible(lo, hi)) continue;
        ++propCellsSeen;
        // (its group with the model renderer, filled anew when a prop of it has changed)
        if (cell.group == 0xffffffffu) {
          cell.group = meshes.AddGroup();
          meshes.SetGroupOrder(cell.group, static_cast<uint32_t>(cz * propCellsX_ + cx));  // [gpuscenery] (the order it is listed in)
        }
        if (cell.changed) {
          meshes.ClearGroup(cell.group);
          for (uint32_t i : cell.ofMap)
            if (!rocks.Held(i))  // ([rockhits] a scarred rock on its own, below)
              meshes.AddToGroup(cell.group, props_[i].model, props_[i].world, props_[i].loneTree && treesOnGround ? TreeDown(props_[i].world) : 0);  // ([treedown])
          for (uint32_t id : cell.made) {
            auto made = madeProps_.find(id);
            // (a hot wreck is held out while it glows: added on its own with its heat, below)
            // ([debrispile] a wreck drawn as its pile, or its model on its own: ListPiles)
            // ([wreckpose] one that keeps its unit's pose: on its own with its bones, below)
            if (made != madeProps_.end() && made->second.model && !made->second.hot && !made->second.pile && !(made->second.posed && wreckPoses))
              meshes.AddToGroup(cell.group, made->second.model, made->second.world, treesOnGround ? made->second.treeLift * Standing(made->second.world) : 0);  // ([treeground] [treedown])
          }
          cell.changed = false;
        }
        meshes.ListGroup(cell.group);
        propsAdded += static_cast<int>(cell.ofMap.size() + cell.made.size());
      }
  }
  // hot metal: the wrecks held out of their groups while they glow, each with its heat (hot_metal.h, HotMetal::Tint)
  posedWrecks_ = 0;  // [wreckpose]
  for (uint32_t id : hotProps_) {
    auto made = madeProps_.find(id);
    if (made == madeProps_.end() || !made->second.model) continue;
    if (made->second.pile && pilesNow_) continue;  // [debrispile] (its pile glows instead)
    const PlacedProp& p = made->second;
    Vec3 centre;
    float radius;
    Sphere(p.model, p.world, &centre, &radius);
    const float age = static_cast<float>(clock_ - p.born), seconds = heat.WreckSeconds(radius);
    // [wreckpose] (a hot wreck wears its pose too)
    const WreckPose* worn = nullptr;
    Mat4 wornWorld = p.world;
    Pose wornPose;
    if (WreckPosed(id, p, &worn, &wornWorld)) {
      wornPose.now = wornPose.next = worn->bones.data();
      wornPose.nowCount = wornPose.nextCount = worn->bones.size();
      ++posedWrecks_;
    }
    if (!GlowShown(p, centre)) {  // [fogglow] (a wreck the army never saw the unit of, out of sight: cold, no light, no smoke)
      meshes.Add(p.model, wornWorld, {1, 1, 1}, 1, worn ? &wornPose : nullptr);
      continue;
    }
    heatTint_ = HotMetal::Tint(age, seconds);
    meshes.Add(p.model, wornWorld, {1, 1, 1}, 1, worn ? &wornPose : nullptr, &heatTint_);
    if (!sidePicture && !extraView) heat.Glowing(id, centre, radius, age, seconds, true);
  }
  ListPiles();  // [debrispile]
  // [wreckpose] the wrecks that keep their unit's pose and are neither hot (above) nor a pile (ListPiles): each on its
  // own with its bones, as the scenery's groups are listed
  {
    const bool before = meshes.addingScenery;
    meshes.addingScenery = true;
    if (wreckPoses)
      for (const auto& [id, worn] : wreckPoses_) {
        auto made = madeProps_.find(id);
        if (made == madeProps_.end() || !made->second.posed || !made->second.model || made->second.hot || made->second.pile || made->second.cell < 0) continue;
        const WreckPose* pose = nullptr;
        Mat4 world = made->second.world;
        if (!WreckPosed(id, made->second, &pose, &world)) continue;
        Pose p;
        p.now = p.next = pose->bones.data();
        p.nowCount = p.nextCount = pose->bones.size();
        meshes.Add(made->second.model, world, {1, 1, 1}, 1, &p);
        ++posedWrecks_;
      }
    meshes.addingScenery = before;
  }
  // [rockhits] the scarred rocks held out of their groups, each with its scars (rock_hits.h, RockHits::Tint; the original
  // look's shading passes them over); those taken away since (reclaimed, or under a structure) not
  for (uint32_t i : rocks.HeldList()) {
    if (i >= props_.size() || !props_[i].model || props_[i].cell < 0) continue;
    const Vec3 scars = rocks.Tint(i);
    meshes.Add(props_[i].model, props_[i].world, {1, 1, 1}, 1, nullptr, &scars);
  }
  // the world beyond the map's edge has the map's trees and rocks too: each stands again in the
  // mirrored copies of the map the ground out there is made of, turned as its mirror image is
  // turned (the model itself is not mirrored: that would turn it inside out), as far out as the
  // ground goes. They follow the map's own: a wood felled on the map is felled out there.
  CpuTimes::Part("scenery beyond the edge listed");
  propsBeyond = 0;
  if (terrain.beyondReach > 0 && terrain.beyondCopies && !propCells_.empty()) {  // (surround: none on the sculpted land yet)
    const float w = static_cast<float>(map.width), h = static_cast<float>(map.height), reach = terrain.beyondReach;
    const float margin = propReach_ + 30;
    for (int tz = -1; tz <= 1; ++tz)
      for (int tx = -1; tx <= 1; ++tx) {
        if (!tx && !tz) continue;
        const float sx = tx ? -1.0f : 1.0f, sz = tz ? -1.0f : 1.0f;
        // (a place x of the map lies at ox + sx * x in this copy)
        const float ox = tx ? static_cast<float>(tx) * w + w : 0, oz = tz ? static_cast<float>(tz) * h + h : 0;
        for (int cz = 0; cz < propCellsZ_; ++cz)
          for (int cx = 0; cx < propCellsX_; ++cx) {
            const PropCell& cell = propCells_[static_cast<size_t>(cz) * static_cast<size_t>(propCellsX_) + static_cast<size_t>(cx)];
            if (cell.ofMap.empty()) continue;
            const float xa = ox + sx * static_cast<float>(cx) * kPropCell, xb = ox + sx * static_cast<float>(cx + 1) * kPropCell;
            const float za = oz + sz * static_cast<float>(cz) * kPropCell, zb = oz + sz * static_cast<float>(cz + 1) * kPropCell;
            const Vec3 lo{std::min(xa, xb) - margin, ranges.low - 20, std::min(za, zb) - margin};
            const Vec3 hi{std::max(xa, xb) + margin, ranges.high + 60, std::max(za, zb) + margin};
            // (only a band along the edge, a quarter of the way the ground goes out: farther out the
            // haze has taken most of it, and trees cost; only near the camera, where a tree is more
            // than a dot; and only what the camera sees)
            const float dx = std::max({-hi.x, lo.x - w, 0.0f}), dz = std::max({-hi.z, lo.z - h, 0.0f});
            // ((sky) as wide as it was before the land far off took the ground farther out: BeyondLand::reach)
            const float band = std::min(reach, 0.6f * std::min(w, h)) * 0.25f + margin;
            if (dx * dx + dz * dz > band * band || !view.BoxVisible(lo, hi)) continue;
            const Vec3 nearest{std::clamp(view.eye.x, lo.x, hi.x), std::clamp(view.eye.y, lo.y, hi.y), std::clamp(view.eye.z, lo.z, hi.z)};
            if (Length(nearest - view.eye) > 450) continue;
            for (uint32_t i : cell.ofMap) {
              Mat4 m = props_[i].world;
              const float s[3] = {sx, 1, sz};
              for (int r = 0; r < 3; ++r)
                for (int k = 0; k < 3; ++k) m.m[r][k] *= s[r] * s[k];
              m.m[0][3] = ox + sx * m.m[0][3];
              m.m[2][3] = oz + sz * m.m[2][3];
              meshes.Add(props_[i].model, m, {1, 1, 1});
              if (props_[i].model && props_[i].model->treeGroup) {  // [treeground]
                // (the group is turned, not mirrored: a tree of it at b stands over the mirror image of where one at (sx, 1, sz) * b
                // would stand on the map)
                Mat4 on = props_[i].world;
                for (int r = 0; r < 3; ++r)
                  for (int k = 0; k < 3; ++k) on.m[r][k] *= s[k];
                meshes.GroundAs(on);
              }
              ++propsBeyond;
            }
          }
      }
  }
  // (surround) the map's sculpted surround has its own scenery (surroundScenery): the squares of it in view, each as a
  // group listed apart (the scene's passes only; no shadow map, not the card's, not in the ray tracing scene)
  surroundPropsListed = 0;
  meshes.apartPixels = surroundSceneryPixels;
  meshes.apartLod = surroundSceneryLod;
  if (terrain.beyondReach > 0 && !terrain.beyondCopies && surroundScenery && !sidePicture)
    for (SurroundCell& cell : surroundCells_) {
      if (!view.BoxVisible(cell.lo, cell.hi)) continue;
      // (thinned with the distance from the eye, by its nearest point: its three lots out to the far end, half-way, the near end)
      const Vec3 nearest{std::clamp(view.eye.x, cell.lo.x, cell.hi.x), std::clamp(view.eye.y, cell.lo.y, cell.hi.y), std::clamp(view.eye.z, cell.lo.z, cell.hi.z)};
      const float away = Length(nearest - view.eye);
      const float reach[3] = {surroundSceneryTo, 0.5f * (surroundSceneryFrom + surroundSceneryTo), surroundSceneryFrom};
      for (int k = 0; k < 3; ++k) {
        if (cell.props[k].empty() || (surroundSceneryTo > surroundSceneryFrom && away > reach[k])) continue;
        GroupSurroundLot(&cell, k);
        meshes.ListGroupApart(cell.group[k]);
        surroundPropsListed += static_cast<int>(cell.props[k].size());
      }
    }
  CpuTimes::Part("frame, ghosts, placed, lines");
  meshes.addingScenery = false;
  // (the original's frame round the map, also with a world that goes on beyond it: Chris, 2026-10-14,
  // "keep the out of bounds thing but just have the mechanical thing")
  if (haveMap_ && FrameShown())
    for (const std::string& border : borders) {
      const bool whole = border.size() > 3 && border.compare(border.size() - 3, 3, ".bp") == 0;
      const Model* model = models.Blueprint(whole ? border : border + ".bp");
      if (!model->ok) continue;
      const Vec3 middle{static_cast<float>(map.width) * 0.5f, groundMiddle_, static_cast<float>(map.height) * 0.5f};
      meshes.Add(model, Mat4::FromTRS(middle, Quat{}, static_cast<float>(map.width) * model->scale), {1, 1, 1});
    }
  // the interface's ghosts, lines and rings
  // ([ghostfaint] the same building queued by several builders comes as one ghost a builder: drawn once. Two see-through
  // ghosts on one place were blended in an order that changed from frame to frame - Chris, 2026-11-06: the green outline
  // "flickers" while one unit of a group still has it in its queue)
  std::vector<const Ghost*> shown;
  for (const Ghost& g : ghosts) {
    bool twin = false;
    for (const Ghost* o : shown) {
      if (g.formation) break;  // [formlook] (hundreds, each one's own place)
      twin = twin || (!o->formation && o->blueprint == g.blueprint && std::fabs(o->position.x - g.position.x) < 0.05f &&
                      std::fabs(o->position.z - g.position.z) < 0.05f && std::fabs(o->heading - g.heading) < 0.01f);
    }
    if (!twin) shown.push_back(&g);
  }
  if (!shown.empty()) {  // [remkinds] (several kinds about to be placed for the first time, as with a template: together)
    std::vector<std::string> kinds;
    for (const Ghost* g : shown)
      if (std::find(kinds.begin(), kinds.end(), g->blueprint) == kinds.end()) kinds.push_back(g->blueprint);
    models.PrefetchNew(kinds);
  }
  for (const Ghost* gp : shown) {
    const Ghost& g = *gp;
    const Model* model = models.Unit(g.blueprint);
    if (!model->ok) continue;
    const Quat turn{0, std::sin(g.heading * 0.5f), 0, std::cos(g.heading * 0.5f)};
    // ([ghostfaint] a ghost over its finished building - a builder still has it queued, as the original shows it - drawn a
    // hair larger, so that its surfaces never lie at the building's own depth and flicker against it)
    meshes.Add(model, Mat4::FromTRS(g.position, turn, model->scale * 1.01f), {0.6f, 0.6f, 0.6f}, 1, nullptr, &g.tint);
    // (on ground never seen that is kept black always the see-through one: the solid one is drawn with the scene, under the black)
    if (ghostLook == 1 || g.formation || (MarksOverFog() && NeverSeen(g.position.x, g.position.z))) meshes.SeeThroughGhost(true);  // [glitches]
  }
  for (const Figure& f : figures) {  // [maptool]
    if (f.hidden) continue;  // [deathtest]
    const Model* model = models.Unit(f.unit, f.original);
    if (!model->ok) continue;
    const Quat turn{0, std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)};
    Pose pose;
    pose.now = pose.next = f.pose.data();
    pose.nowCount = pose.nextCount = f.pose.size();
    const bool posed = !f.pose.empty() && f.pose.size() == model->bones.size();
    meshes.Add(model, Mat4::FromTRS(f.position, turn, model->scale), f.color, 1, posed ? &pose : nullptr);
    if (const auto parts = figureParts.find(f.unit); parts != figureParts.end() && parts->second.model.ok && !f.original) {  // [unitparts]
      Pose own;
      own.now = own.next = parts->second.pose.data();
      own.nowCount = own.nextCount = parts->second.pose.size();
      if (!parts->second.glows.empty()) own.glows = parts->second.glows.data(), own.glowCount = static_cast<uint32_t>(parts->second.glows.size());  // [smalllights]
      meshes.Add(&parts->second.model, Mat4::FromTRS(f.position, turn, model->scale), f.color, 1, parts->second.pose.size() == parts->second.model.bones.size() ? &own : nullptr);
      if (parts->second.belts.ok) meshes.Add(&parts->second.belts, Mat4::FromTRS(f.position, turn, model->scale), f.color, 1, parts->second.pose.size() == parts->second.belts.bones.size() ? &own : nullptr, nullptr, parts->second.treads);  // [treads]
    }
    // [unitlights] its lights at night as in a game, and what lights_show draws over them
    const bool marked = lightMarks.unit.empty() || lightMarks.unit == f.unit;
    lampAlone_ = marked && lightMarks.alone ? lightMarks.light : -1;
    AddLamps(model, f.position, turn, posed ? &pose : nullptr, &f.color, 0, FigureStructure(f.unit));
    lampAlone_ = -1;
    if (marked && lightMarks.show) DrawFigureLights(f);
  }
  if (!standingHidden)  // [ownmap]
    for (const Figure& f : standing) {
      const Model* model = FigureModel(f);
      if (!model || !model->ok) continue;
      const Quat turn{0, std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)};
      meshes.Add(model, FigurePlace(f, *model), f.color);
      if (!f.wreck) AddLamps(model, f.position, turn, nullptr, &f.color, 0, FigureStructure(f.unit));
    }
  // what the script places that is an ordinary model (the others are drawn after the water, placed.h)
  for (const PlacedMesh& p : placed) {
    if (p.hidden || PlacedMeshes::Flat(p.shader)) continue;
    const Model* model = models.Mesh(p.mesh, p.texture, p.shader, p.uniformScale);
    if (!model->ok) continue;
    Mat4 at = Mat4::FromTRS(p.position, p.orientation, ModelCache::MeshScale(p.uniformScale));
    for (int row = 0; row < 3; ++row) {
      at.m[row][0] *= p.scale.x;
      at.m[row][1] *= p.scale.y;
      at.m[row][2] *= p.scale.z;
    }
    meshes.Add(model, at, p.color);
  }
  // the interface's pictures on the ground, for this frame
  if (!photoDecals.empty()) userDecals.insert(userDecals.end(), photoDecals.begin(), photoDecals.end());  // [ownmap] (taken off again below)
  for (const UserDecal& d : userDecals) {
    if (d.texture.empty() || d.sizeX <= 0 || d.sizeZ <= 0) continue;
    const gfx::Texture t = textures.Get(d.texture, gfx::Texture{});
    if (!t) continue;
    const float y = haveMap_ ? GroundHeight(Clamp(d.x, 0, static_cast<float>(map.width)), Clamp(d.z, 0, static_cast<float>(map.height))) : 0;
    decals.AddMark(t, {d.x, y, d.z}, d.sizeX, d.sizeZ, 0);
  }
  userDecals.resize(userDecals.size() - photoDecals.size());
  // (0xAARRGGBB to the debug drawing's 0xAABBGGRR)
  // ([ghostnight] the interface's guide lines and rings are of one strength, plain by day; in the night's picture, which
  // is shown many times brighter, a ghost's outline burned with a wide halo: the night's dimming of glowing things, as
  // the range rings' (ranges.cpp))
  const float lineNight = look == Look::Modern ? std::clamp(lights.night, 0.0f, 1.0f) : 1.0f;
  auto swapped = [lineNight](uint32_t c) {
    auto dim = [lineNight](uint32_t v) { return static_cast<uint32_t>(static_cast<float>(v & 0xffu) * lineNight + 0.5f); };
    return (c & 0xff000000u) | (dim(c) << 16) | (dim(c >> 8) << 8) | dim(c >> 16);
  };
  const Vec3 lift{0, 0.15f, 0};
  // [waterguide] whether a line's end lies on the water: at its surface, the ground there under it (a building on the sea bed has
  // its guide down there, with the ground)
  const bool waves = guidesOverWater && haveMap_ && map.water.present;
  auto afloat = [&](Vec3 p) {
    return waves && p.y > map.water.elevation - 0.05f && p.y < map.water.elevation + 0.05f &&
           map.Height(Clamp(p.x, 0, static_cast<float>(map.width)), Clamp(p.z, 0, static_cast<float>(map.height))) < map.water.elevation;
  };
  // (with `unexplored`: a guide on ground never seen is drawn over its black, after the fog of war's pass)
  const auto inBlack = [&](Vec3 a, Vec3 b) { return MarksOverFog() && (NeverSeen(a.x, a.z) || NeverSeen(b.x, b.z)); };
  for (const Line& l : lines) {
    const bool black = inBlack(l.a, l.b);
    DebugDraw& draw = black ? drawOnBlack : this->draw;
    if (!black && l.width > 1.25f && (afloat(l.a) || afloat(l.b))) {  // [waterguide]
      const float pull = std::max(guidePull, 0.0f);
      const uint32_t c = swapped(l.color);
      if (pull > 0) drawOnWater.WideLine(l.a + lift, l.b + lift, 0xff000000u | ((((c >> 16) & 0xffu) / 5) << 16) | ((((c >> 8) & 0xffu) / 5) << 8) | ((c & 0xffu) / 5), l.width + 2, pull * 0.97f);
      drawOnWater.WideLine(l.a + lift, l.b + lift, c, l.width, pull);
    } else if (l.width > 1.25f && guidePull > 0) {  // [glitches] over the ground cover, with a dark edge
      const uint32_t c = swapped(l.color);  // (the edge: its own colour at a fifth, so a red guide's edge is a dark red)
      const uint32_t dark = 0xff000000u | ((((c >> 16) & 0xffu) / 5) << 16) | ((((c >> 8) & 0xffu) / 5) << 8) | ((c & 0xffu) / 5);
      draw.WideLine(l.a + lift, l.b + lift, dark, l.width + 2, guidePull * 0.97f);
      draw.WideLine(l.a + lift, l.b + lift, swapped(l.color), l.width, guidePull);
    } else if (l.width > 1.25f) draw.WideLine(l.a + lift, l.b + lift, swapped(l.color), l.width);
    else draw.Line(l.a + lift, l.b + lift, swapped(l.color));
  }
  for (const Line& l : photoLines) draw.WideLine(l.a, l.b, swapped(l.color), l.width, 1.5f);  // [ownmap]
  for (const Line& l : toolLines) draw.WideLine(l.a, l.b, swapped(l.color), l.width, toolPull);  // [outline]
  for (const Ring& r : rings) {
    // along the ground, in as many pieces as its size asks for
    const int pieces = std::clamp(static_cast<int>(r.radius * 2), 24, 160);
    Vec3 before;
    for (int i = 0; i <= pieces; ++i) {
      const float a = static_cast<float>(i) / static_cast<float>(pieces) * 6.2831853f;
      Vec3 p{r.centre.x + std::cos(a) * r.radius, 0, r.centre.z + std::sin(a) * r.radius};
      p.y = (haveMap_ ? GroundHeight(Clamp(p.x, 0, static_cast<float>(map.width)), Clamp(p.z, 0, static_cast<float>(map.height))) : r.centre.y) + 0.2f;
      if (i) (inBlack(before, p) ? drawOnBlack : draw).Line(before, p, swapped(r.color));
      before = p;
    }
  }
  CpuTimes::Part(nullptr);
}

std::vector<Vec3> World::WreckPlaces(size_t most) const {
  std::vector<Vec3> places;
  for (const auto& made : madeProps_) {
    if (places.size() >= most) break;
    const Model* m = made.second.model;
    if (m && !m->lods.empty() && m->lods[0].wreck) places.push_back({made.second.world.m[0][3], made.second.world.m[1][3], made.second.world.m[2][3]});
  }
  return places;
}

int World::PropCellAt(const Mat4& world) const {
  if (propCells_.empty()) return -1;
  const int cx = std::clamp(static_cast<int>(world.m[0][3] / kPropCell), 0, propCellsX_ - 1);
  const int cz = std::clamp(static_cast<int>(world.m[2][3] / kPropCell), 0, propCellsZ_ - 1);
  return cz * propCellsX_ + cx;
}

// Puts a prop that has a model into its square's list (`key`: its index in props_, or a made one's
// entity id), and takes one out again.
void World::ListProp(PlacedProp* prop, uint32_t key, bool made) {
  prop->cell = prop->model && (made || !propsHidden_.count(key)) ? PropCellAt(prop->world) : -1;  // ([props] not one our overlay takes away)
  if (prop->cell < 0) return;
  PropCell& cell = propCells_[static_cast<size_t>(prop->cell)];
  cell.changed = true;
  (made ? cell.made : cell.ofMap).push_back(key);
  // how far it reaches from its place: its bounds' far corner, by the matrix's largest scale
  const Model* m = prop->model;
  float scale = 0;
  for (int k = 0; k < 3; ++k) scale = std::max(scale, Length(Vec3{prop->world.m[0][k], prop->world.m[1][k], prop->world.m[2][k]}));
  propReach_ = std::max(propReach_, std::max(Length(m->boundsMin), Length(m->boundsMax)) * scale);
}

// (surround) The scenery of the map's sculpted surround (World::surroundScenery): the file its json names, in the map's
// own decor format, read and placed the first time it is wanted. Each piece by the blueprint the season draws it in, as
// the map's props; on the surround's ground as it is drawn (the file has the heights of the surround as it came: within
// the strip joined to the map's edge the ground was moved, Surround::JoinMoved); nothing inside the map (a piece the
// file has there is left out: the map's own props stand there). Listed by squares, each with its box.
bool World::ReadSurroundScenery(bool beside) {
  const auto started = std::chrono::steady_clock::now();
  auto spent = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count(); };
  if (!sceneryRead_) {
    const std::string& path = terrain.mapPath;
    if (surround.Decor().empty() || path.find('/') == std::string::npos) {
      surroundSceneryTried_ = true;
      return true;
    }
    sceneryRead_ = std::make_unique<SceneryRead>();
    SceneryRead* r = sceneryRead_.get();
    r->name = path.substr(0, path.find_last_of('/') + 1) + surround.Decor();
    r->reading = std::async(beside ? std::launch::async : std::launch::deferred, [this, r] {
      const auto file = vfs_->ReadFile(r->name);
      r->found = static_cast<bool>(file);
      r->read = file && LoadDecor(*file, &r->list, &r->why);
    });
  }
  SceneryRead& r = *sceneryRead_;
  if (r.reading.valid()) {
    if (beside && r.reading.wait_for(std::chrono::seconds(0)) == std::future_status::timeout) return false;
    r.reading.get();
    if (!r.read) {
      fprintf(stderr, "render: the surround's scenery %s: %s (none is drawn)\n", r.name.c_str(), r.found ? r.why.c_str() : "no such file");
      surround.LetGoAsCame();
      surroundSceneryTried_ = true;
      sceneryRead_.reset();
      return true;
    }
  }
  const std::vector<MapProp>& list = r.list;
  const SeasonLook& seasonal = terrain.SeasonOf();
  if (!r.asked) {  // (their models' files read on the worker threads first, all together)
    r.asked = true;
    std::vector<std::string> kinds;
    std::unordered_set<std::string> seen;
    for (const MapProp& p : list) {
      const std::string* crest = mapLook.Crest(p.blueprint, p.position.x, p.position.z);  // [m1crest] (none: null)
      if (seen.insert(crest ? *crest : p.blueprint).second) kinds.push_back(crest ? *crest : seasonal.Prop(p.blueprint));
    }
    if (beside) models.AskKinds(kinds);  // (made a few a frame, their files read beside the frames)
    else models.PrefetchBlueprints(kinds);
    r.ms += spent(), r.most = std::max(r.most, spent());
    if (beside) return false;
  }
  if (beside && models.KindsAsked()) return false;
  const float w = static_cast<float>(map.width), h = static_cast<float>(map.height);
  auto kindNumber = [&](const std::string& blueprint) {
    const auto [it, fresh] = r.kindNumbers.emplace(blueprint, static_cast<uint32_t>(surroundKinds_.size()));
    if (fresh) surroundKinds_.push_back(blueprint);
    return it->second;
  };
  auto& kindModels = r.kindModels;
  auto& cellOf = r.cellOf;
  auto& treesIn = r.treesIn;
  int &inside = r.inside, &unread = r.unread, &trees = r.trees;
  float& farthestTree = r.farthestTree;
  ++r.steps;
  for (; r.at < list.size(); ++r.at) {
    if (beside && r.at % 64 == 0 && spent() > 1.5) {  // (the rest with the next frames: nothing of it is drawn before the edge changes)
      r.ms += spent(), r.most = std::max(r.most, spent());
      return false;
    }
    const MapProp& p = list[r.at];
    if (p.position.x >= 0 && p.position.x <= w && p.position.z >= 0 && p.position.z <= h) {
      ++inside;
      continue;
    }
    const std::string* crest = mapLook.Crest(p.blueprint, p.position.x, p.position.z);  // [m1crest] (none: null, the kind as before)
    const std::string& kindName = crest ? *crest : p.blueprint;
    auto known = kindModels.find(kindName);
    const Model* model = known != kindModels.end() ? known->second : kindModels.emplace(kindName, PropKindModel(models, meshes, mapLook, seasonal, crest, p.blueprint)).first->second;
    if (!model->ok) {
      ++unread;
      continue;
    }
    const Vec3 s = p.scale * model->scale;
    const float y = p.position.y + surround.JoinMoved(p.position.x, p.position.z);
    PlacedProp placed{model, Mat4{{{p.axisX.x * s.x, p.axisY.x * s.y, p.axisZ.x * s.z, p.position.x},
                                   {p.axisX.y * s.x, p.axisY.y * s.y, p.axisZ.y * s.z, y},
                                   {p.axisX.z * s.x, p.axisY.z * s.y, p.axisZ.z * s.z, p.position.z},
                                   {0, 0, 0, 1}}}};
    surroundProps_.push_back(placed);
    surroundKind_.push_back(kindNumber(p.blueprint));
    ListSurroundProp(static_cast<uint32_t>(surroundProps_.size() - 1), &cellOf);
    // (a tree, as the map's are told: it sways and stands a world unit high or more)
    const float tall = (model->boundsMax.y - model->boundsMin.y) * Length(Vec3{placed.world.m[0][1], placed.world.m[1][1], placed.world.m[2][1]});
    if (!model->lods.empty() && model->lods[0].sway > 0 && tall >= 1.0f) {
      ++trees;
      if (treesIn.size() < surroundCells_.size()) treesIn.resize(surroundCells_.size(), 0);  // [surshadow] (checks)
      ++treesIn[static_cast<size_t>(surroundProps_.back().cell)];
      const float dx = std::max({-p.position.x, p.position.x - w, 0.0f}), dz = std::max({-p.position.z, p.position.z - h, 0.0f});
      farthestTree = std::max(farthestTree, std::sqrt(dx * dx + dz * dz));
    }
  }
  if (getenv("MOHO64_DEBUG_SURROUND_TREES")) {  // [surshadow] (checks: the squares where its trees stand thickest, to aim a camera at)
    std::vector<size_t> order(treesIn.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return treesIn[a] > treesIn[b]; });
    for (size_t k = 0; k < std::min<size_t>(order.size(), 6); ++k) {
      const SurroundCell& cell = surroundCells_[order[k]];
      printf("render: the surround's trees: %d in the square round %.0f, %.0f (ground about %.1f)\n", treesIn[order[k]], (cell.lo.x + cell.hi.x) * 0.5f,
             (cell.lo.z + cell.hi.z) * 0.5f, cell.lo.y);
    }
  }
  surround.LetGoAsCame();
  textures.DropFetched();
  // (where the trees thin out: the visuals session's tool sets them thick over the first 36 hundredths of the way to where
  // the last stands, 150 of 420 world units, and fewer and fewer from there)
  surroundTrees_[0] = 0.36f * farthestTree;
  surroundTrees_[1] = farthestTree;
  surround.TreesGiven(&surroundTrees_[0], &surroundTrees_[1]);  // (the json's own "decor_trees", where it says)
  r.ms += spent(), r.most = std::max(r.most, spent());
  printf("render: the surround's scenery: %zu pieces of %zu kinds in %zu squares from %s, %d of them trees out to %.0f world units past the edge"
         "%s (read and placed in %.0f ms of the frames' time, %.1f ms the most in one of %d)\n",
         surroundProps_.size(), kindModels.size(), surroundCells_.size(), r.name.c_str(), trees, farthestTree,
         inside || unread ? (", " + std::to_string(inside) + " inside the map and " + std::to_string(unread) + " whose model cannot be read left out").c_str() : "",
         r.ms, r.most, r.steps);
  surroundSceneryTried_ = true;
  sceneryRead_.reset();
  return true;
}

void World::ListSurroundProp(uint32_t slot, std::unordered_map<uint64_t, uint32_t>* cellOf) {
  PlacedProp& placed = surroundProps_[slot];
  const int cx = static_cast<int>(std::floor(placed.world.m[0][3] / kSurroundCell)), cz = static_cast<int>(std::floor(placed.world.m[2][3] / kSurroundCell));
  const uint64_t key = static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32 | static_cast<uint32_t>(cz);
  auto found = cellOf->find(key);
  if (found == cellOf->end()) {
    found = cellOf->emplace(key, static_cast<uint32_t>(surroundCells_.size())).first;
    surroundCells_.emplace_back();
    surroundCells_.back().lo = {1e30f, 1e30f, 1e30f};
    surroundCells_.back().hi = {-1e30f, -1e30f, -1e30f};
  }
  SurroundCell& cell = surroundCells_[found->second];
  Vec3 centre;
  float radius;
  Sphere(placed.model, placed.world, &centre, &radius);
  const float up = treesOnGround && placed.model->treeGroup ? 8.0f : 0.0f;  // [treeground] (how far a tree of it may stand over or under the group)
  cell.lo = {std::min(cell.lo.x, centre.x - radius), std::min(cell.lo.y, centre.y - radius - up), std::min(cell.lo.z, centre.z - radius)};
  cell.hi = {std::max(cell.hi.x, centre.x + radius), std::max(cell.hi.y, centre.y + radius + up), std::max(cell.hi.z, centre.z + radius)};
  cell.props[SurroundLot(slot)].push_back(slot);
  cell.changed[SurroundLot(slot)] = true;
  placed.cell = static_cast<int>(found->second);
}

// [surahead] The surround read ahead is taken (waited for, where its thread is not done): from here the surround is the
// frame's own again. Says how long the reading took beside the load and how long this waited.
void World::TakeSurroundAhead() {
  if (!surroundAhead_.valid()) return;
  const auto started = std::chrono::steady_clock::now();
  const SurroundAhead r = surroundAhead_.get();
  if (!r.found) return;
  if (r.upper) surround.SetUpper(r.upperOf);
  printf("render: the map's surround: read ahead beside the load in %.0f ms (its upper layer %s); the first frame waited %.1f ms for it\n", r.ms,
         r.upper ? "with it" : "not", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
}

// [edgelive] The map's edge for this frame (world.h). The sculpted land's first use in a running match is made ready a step
// a frame with the edge drawn as it was; at a map's first frame at once, as ever.
// [unitslive] (world.h, originalUnits)
void World::StepUnits() {
  if (originalUnits == models.UnitsPlain()) {
    unitsAsked_ = false;
    if (rays.makeMs > 0 && --unitsRaysFew_ <= 0) rays.makeMs = 0;
    if (!unitsLater_.empty() && aheadRoom_ && AheadBegun()) {
      ModelNeeds();
      const size_t from = unitsLater_.size() - std::min<size_t>(unitsLater_.size(), 2);
      models.MakeAhead({unitsLater_.begin() + static_cast<std::ptrdiff_t>(from), unitsLater_.end()});
      unitsLater_.resize(from);
    }
    return;
  }
  if (haveMap_ && readAhead && !kindsSeen_.empty()) {
    // (the ray tracing scene is built each frame: only then does what is prepared for it get done. Ray tracing switched on
    // after the map opened is drawn from the next map on, kNoRayShaders)
    const bool raysDrawn = rayView || ((rayReflections || rayLightShadows) && RayShadersOn() && look == Look::Modern);
    // (asked again for what was first seen while the others were being made)
    const size_t of = kindsSeen_.size() + shotsSeen_.size();
    if (!unitsAsked_ || unitsAskedPlain_ != originalUnits || (of != unitsAskedOf_ && models.UnitsAsked(originalUnits) == 0)) {
      unitsAsked_ = true, unitsAskedPlain_ = originalUnits, unitsAskedOf_ = of;
      unitsLeft_ = 0, unitsStill_ = 0, unitsRays_ = 0, unitsRayed_.clear();
      unitsWreck_ = 0, unitsWrecks_.clear(), unitsPads_ = 0;
      std::unordered_set<std::string> kinds = kindsSeen_, lying;
      for (const auto& [id, event] : propsKept_)  // (what lies as a wreck without having been seen alive)
        if (const std::string unit = WreckOf(event.blueprint, event.mesh); !unit.empty()) {
          kinds.insert(unit);
          if (event.kind != FramePropEvent::Destroy && lying.insert(unit + "|" + event.mesh).second) unitsWrecks_.push_back(event);
        }
      ModelNeeds();
      models.AskUnits(originalUnits, {kinds.begin(), kinds.end()}, {shotsSeen_.begin(), shotsSeen_.end()});
      if (raysDrawn && RaysReady()) unitsRayed_.assign(kinds.begin(), kinds.end());
    }
    if (const size_t left = models.UnitsAsked(originalUnits)) {
      unitsStill_ = left == unitsLeft_ ? unitsStill_ + 1 : 0;
      unitsLeft_ = left;
      if (unitsStill_ < 1200) return;  // (a file that never comes keeps nobody waiting: what is missing is made as it is first drawn)
    }
    const auto started = std::chrono::steady_clock::now();
    while (unitsRays_ < unitsRayed_.size()) {
      if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() > 1.5) return;
      rays.PrepareModel(models.UnitIn(originalUnits, unitsRayed_[unitsRays_++]), true);
    }
    while (unitsWreck_ < unitsWrecks_.size()) {
      if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() > 1.5) return;
      const FramePropEvent& event = unitsWrecks_[unitsWreck_++];
      models.Within(originalUnits, [&] {
        const Model* wreck = PropModel(event.blueprint, event.mesh);
        PileKind(WreckOf(event.blueprint, event.mesh));
        if (!unitsRayed_.empty() && wreck && wreck->ok) rays.PrepareModel(wreck, true);
      });
    }
    if (!unitsRayed_.empty() && !rays.Prepared() && raysDrawn && ++unitsPads_ < 1200) return;
    if (!originalUnits && TarmacsWanted() && !decals.TarmacsReady() && ++unitsPads_ < 1200) return;
  }
  unitsAsked_ = false;
  unitsRayed_.clear();
  unitsWrecks_.clear();
  ModelNeeds();
  models.ShowUnits(originalUnits);
  unitsLater_.assign(kindsAhead_.begin(), kindsAhead_.end());
  if (haveMap_ && !kindsSeen_.empty()) rays.makeMs = 4, unitsRaysFew_ = 120;  // (what was not made before it: laid over the next frames)
  // what was looked up by the units' and shots' names, and what holds a model of theirs
  unitModels_.clear();
  unitKinds_.clear();
  shotModels_.clear();
  shotsByUnit_.clear();
  effects.ForgetShotKinds();
  effects.ForgetModels();
  meshes.ForgetLevels();
  entityModels_.clear();
  entityMeshes_.clear();
  wear.ForgetBoxes();
  debrisWarm_ = false;
  // the wrecks that lie: each laid again as the simulation last had it, what the picture has worked out of it kept
  std::vector<FramePropEvent> again;
  for (const auto& [key, event] : propsKept_)
    if ((key >> 32) == 0 && event.mapIndex < 0 && event.kind != FramePropEvent::Destroy && madeProps_.count(event.id) && !WreckOf(event.blueprint, event.mesh).empty())
      again.push_back(event);
  std::sort(again.begin(), again.end(), [](const FramePropEvent& a, const FramePropEvent& b) { return a.tick != b.tick ? a.tick < b.tick : a.id < b.id; });
  propReveal_ = true;
  for (FramePropEvent& event : again) {
    event.kind = FramePropEvent::Change;  // (no new death: nothing burnt, nothing asked of whether it was seen)
    ApplyPropEvent(event);
  }
  propReveal_ = false;
  printf("render: the units are the %s from here on (%zu kinds seen, %zu wrecks laid again)\n", originalUnits ? "game's own" : "remastered ones", kindsSeen_.size(), again.size());
}

// (the unit a prop is the wreck of, by its blueprint and the mesh a script set: PropModel's own rule; "" none)
std::string World::WreckOf(const std::string& blueprint, const std::string& mesh) {
  std::string of = blueprint, low = mesh;
  for (std::string* s : {&of, &low})
    for (char& c : *s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const size_t slash = low.rfind('/'), end = low.rfind("_mesh_wreck");
  if (of.find("defaultwreckage") == std::string::npos || slash == std::string::npos || end == std::string::npos || end <= slash) return std::string();
  return low.substr(slash + 1, end - slash - 1);
}

float World::BeyondReachOf(bool sculpted) const {
  if (sculpted) return surround.Reach();
  return (beyondLand ? std::clamp(distantLand.reach, 0.6f, 1.0f) : 0.6f) * static_cast<float>(std::min(map.width, map.height));
}

void World::StepEdge() {
  if (!haveMap_) return;
  HitchLog::Scope note("the map's edge made ready:", "");
  if ((sidePicture || extraView) && edge_.known) return;  // (a picture for something else between, or another window's: the game's frame's)
  const EdgeShown want{true, worldBeyond, frame, mapSurround};
  const bool first = !edge_.known, land = want.beyond && want.surround && !legacyMap;
  distantLand.mayWait = first || sidePicture;
  distantLand.copiesReach = land && surround.Usable() ? 0 : BeyondReachOf(false);  // [dryring] (the edge asked for)
  // (the far land for the edge asked for made beside the frames too: its reach is that edge's)
  auto farReady = [&] { return !beyondLand || look != Look::Modern || (distantLand.PipelinesReady(device_) & distantLand.Ready(device_, BeyondReachOf(land && surround.Usable()))); };
  if (first) edge_ = want;
  else if (want.frame && !edge_.frame && !FrameReady()) return;
  else if (!want.beyond) edge_ = want;
  else if ((!land || (edge_.beyond && edge_.surround) || SurroundReady()) && farReady() && (!land || SceneryGrouped())) edge_ = want;
  if (land && surroundAhead_.valid() && edge_.beyond && edge_.surround) {  // (first; or never left)
    TakeSurroundAhead();
    surroundTried_ = true;
  }
}

// [surahead] (world.h)
void World::ReadSurroundAhead() {
  const std::string& mapPath = terrain.mapPath;
  if (!surroundAhead || legacyMap || mapPath.size() <= 6 || mapPath.compare(mapPath.size() - 6, 6, ".scmap") != 0) return;
  surroundAhead_ = std::async(std::launch::async, [this, path = terrain.mapPath] {
    const auto started = std::chrono::steady_clock::now();
    SurroundAhead r;
    const std::string name = path.substr(0, path.size() - 6) + "_surround.json";
    if (auto json = vfs_->ReadFile(name)) {
      r.found = true;
      const std::string folder = path.substr(0, path.find_last_of('/') + 1);
      std::string why;
      if (!surround.Open(map, *json, [&](const std::string& file) { return vfs_->ReadFile(folder + file); }, &why)) {
        fprintf(stderr, "render: %s: %s (beyond the edge the map laid out again is drawn)\n", name.c_str(), why.c_str());
      } else if (surround.HasMasks() && !map.albedo[9].texture.empty()) {
        if (const auto upper = vfs_->ReadFile(moho::Vfs::Normalize(terrain.UpperFile()))) r.upper = terrain.UpperByLayer(r.upperOf, &*upper);
      }
    }
    r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    return r;
  });
}

bool World::FrameReady() {
  if (!readAhead) return true;
  if (bordersAsked_ != borders) {
    bordersAsked_ = borders;
    std::vector<std::string> kinds;
    for (const std::string& b : borders) kinds.push_back(b.size() > 3 && b.compare(b.size() - 3, 3, ".bp") == 0 ? b : b + ".bp");  // (as Begin draws them)
    models.AskKinds(kinds);
  }
  return models.KindsAsked() == 0;
}

bool World::SurroundReady() {
  if (surroundAhead_.valid()) {
    if (surroundAhead_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    TakeSurroundAhead();
    surroundTried_ = true;
    return false;
  }
  if (!surroundTried_) {
    ReadSurroundAhead();
    if (!surroundAhead_.valid()) OpenSurround();
    return false;
  }
  if (!surround.Usable()) return true;  // (the map laid out again)
  if (surroundScenery && !surroundSceneryTried_) {
    ReadSurroundScenery(readAhead);
    return false;
  }
  if (map.water.present) {  // (the original look's water by that land)
    device_->BeginBackgroundPipelines();
    water.PrepareClassic(true);
    device_->EndBackgroundPipelines();
    if (look != Look::Modern) water.HurryClassic();
  }
  const bool ready = surround.Ready(device_, snowLying > 0 || snow > 0);
  return ready && (look == Look::Modern || water.ClassicReady());
}

// The squares of the scenery handed to the model renderer, a few a frame, before any of them is drawn (Begin does it for a
// square's first frame in view: all in view in one frame, where the edge changes).
bool World::SceneryGrouped() {
  if (!surroundScenery) return true;
  const auto started = std::chrono::steady_clock::now();
  for (SurroundCell& cell : surroundCells_)
    for (int k = 0; k < 3; ++k) {
      if (!cell.changed[k] || cell.props[k].empty()) continue;
      if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() > 1.5) return false;
      GroupSurroundLot(&cell, k);
    }
  return true;
}

void World::GroupSurroundLot(SurroundCell* cell, int lot) {
  if (cell->group[lot] == 0xffffffffu) cell->group[lot] = meshes.AddGroup();
  else if (cell->changed[lot]) meshes.ClearGroup(cell->group[lot]);
  if (cell->changed[lot])
    for (uint32_t i : cell->props[lot])
      if (!surroundHidden_.count(i)) meshes.AddToGroup(cell->group[lot], surroundProps_[i].model, surroundProps_[i].world);
  cell->changed[lot] = false;
}

void World::OpenSurround() {
  surroundTried_ = true;
  const std::string& path = terrain.mapPath;
  if (path.size() <= 6 || path.compare(path.size() - 6, 6, ".scmap") != 0) return;
  const std::string name = path.substr(0, path.size() - 6) + "_surround.json";
  if (auto json = vfs_->ReadFile(name)) {
    const std::string folder = path.substr(0, path.find_last_of('/') + 1);
    std::string why;
    if (!surround.Open(map, *json, [&](const std::string& file) { return vfs_->ReadFile(folder + file); }, &why))
      fprintf(stderr, "render: %s: %s (beyond the edge the map laid out again is drawn)\n", name.c_str(), why.c_str());
  }
}

void World::SurroundBeforeHeights(bool edge) {
  if (surroundAhead_.valid()) {
    TakeSurroundAhead();
    surroundTried_ = surroundEarly_ = true;
  }
  if (edge && surroundEarly_) surroundTried_ = false;
}

// (surround) The map before is gone: its surround's scenery with it (their groups emptied; looked for again when wanted).
void World::ForgetSurroundScenery() {
  for (SurroundCell& cell : surroundCells_)
    for (uint32_t group : cell.group)
      if (group != 0xffffffffu) meshes.ClearGroup(group);
  surroundCells_.clear();
  surroundProps_.clear();
  surroundKinds_.clear();
  surroundKind_.clear();
  surroundSceneryTried_ = false;
  sceneryRead_.reset();
  surroundTrees_[0] = surroundTrees_[1] = 0;
}

void World::UnlistProp(PlacedProp* prop, uint32_t key, bool made) {
  if (prop->cell < 0 || static_cast<size_t>(prop->cell) >= propCells_.size()) return;
  PropCell& cell = propCells_[static_cast<size_t>(prop->cell)];
  cell.changed = true;
  std::vector<uint32_t>& list = made ? cell.made : cell.ofMap;
  for (size_t i = 0; i < list.size(); ++i)
    if (list[i] == key) {
      list[i] = list.back();
      list.pop_back();
      break;
    }
  prop->cell = -1;
}

// [underfoot] Chris's second test (2026-11-04, his picture "foliage shouldn't be glitching into a structure. If a structure is
// built the foliage below should be removed"): a bush's leaves stood out of a building's walls. They were the map's
// render-only props (its decor: the plants, small rocks and branches kept out of the .scmap so that the simulation never
// makes them, scmap.h LoadDecor; on SETONS_R 43,326 of its 55,172), which nothing ever took away: the simulation does not
// know them, and the ground cover's pressing (grass.cpp, kTrample) is for the grass's cards and 3D plants alone. A
// structure (IsStructure: its blueprint's MotionType none) that stands or is being built now takes those whose place lies
// within its model's box on the ground, turned as it stands and kUnderfootMargin wider all round, out of their squares'
// lists the first frame it is listed (as one gone is taken out, ApplyPropEvent: its square's group filled anew), and
// gives them back once it is no longer in the frame (ReleaseClearings), unless another structure still stands over them:
// each prop counts the structures over it (a mass extractor upgraded: the new one is built over the old, which goes when
// it is done). Only once a structure: a structure does not move. A stream's water is drawn by its own pass, whatever stands
// on it. [simunder] (Chris's third test, 2026-11-05: plants still poked into structures) A prop is taken when its leaves
// reach into the box, not only when its root stands in it (kLeafReach: a bush rooted beside a mass extractor in his big test's
// game spread its leaves over it); and the simulation's own props (the .scmap's trees and bushes, reclaimable or not) are
// taken out of the picture the same way, the simulation keeping them. A change the game makes to one taken (felled, burnt,
// reclaimed: ApplyPropEvent) hands it back first (ForgetUnderfoot), and the game's word stands.
namespace {
constexpr float kUnderfootMargin = 0.25f;  // world units round a structure's box: a bush rooted at its very edge goes too
constexpr float kLeafShare = 0.6f, kLeafReachMost = 2.0f;  // [simunder] a prop's leaves reach this share of its width, at most this far
// [wideunder] A picture-only piece wider than this on the ground (a stretch of a map's sea cliff, up to 64 units long) is the
// land's own shape, not something growing where the building stands: it stays, wherever its root lies, and with it the pieces
// rooted at the very same place (one stretch is laid as several: its face, its top, its wet foot, each of its own width).
constexpr float kUnderfootWidest = 16.0f;
}  // namespace

void World::ClearUnderStructure(uint32_t id, const Model* model, Vec3 position, const Quat& orientation) {
  if (!clearUnderStructures || props_.empty() || propCells_.empty() || !model || !model->ok) return;  // ([simunder] the .scmap's props too)
  auto [entry, fresh] = clearings_.try_emplace(id);
  entry->second.stamp = frameStamp_;
  if (!fresh) return;
  // its box on the ground: its bounds' middle, its two ways along the ground and half its size along each, in the world
  const float scale = model->scale;
  const Vec3 lo = model->boundsMin * scale, hi = model->boundsMax * scale;
  const Vec3 middle = position + Rotate(orientation, Vec3{0.5f * (lo.x + hi.x), 0, 0.5f * (lo.z + hi.z)});
  const Vec3 across = Rotate(orientation, Vec3{1, 0, 0}), along = Rotate(orientation, Vec3{0, 0, 1});
  const float acrossFlat = std::sqrt(across.x * across.x + across.z * across.z), alongFlat = std::sqrt(along.x * along.x + along.z * along.z);
  if (acrossFlat < 1e-4f || alongFlat < 1e-4f) return;  // (on its side: nothing to stand over)
  const float ax = across.x / acrossFlat, az = across.z / acrossFlat, fx = along.x / alongFlat, fz = along.z / alongFlat;
  const float halfAcross = 0.5f * (hi.x - lo.x) * acrossFlat + kUnderfootMargin, halfAlong = 0.5f * (hi.z - lo.z) * alongFlat + kUnderfootMargin;
  // (the squares its box reaches, by its corners' extent on the map)
  const float reachX = std::fabs(ax) * halfAcross + std::fabs(fx) * halfAlong + kLeafReachMost,
              reachZ = std::fabs(az) * halfAcross + std::fabs(fz) * halfAlong + kLeafReachMost;  // ([simunder] and leaves reaching in)
  const int cx0 = std::clamp(static_cast<int>((middle.x - reachX) / kPropCell), 0, propCellsX_ - 1);
  const int cz0 = std::clamp(static_cast<int>((middle.z - reachZ) / kPropCell), 0, propCellsZ_ - 1);
  const int cx1 = std::clamp(static_cast<int>((middle.x + reachX) / kPropCell), 0, propCellsX_ - 1);
  const int cz1 = std::clamp(static_cast<int>((middle.z + reachZ) / kPropCell), 0, propCellsZ_ - 1);
  std::vector<uint32_t>& taken = entry->second.props;
  std::vector<Vec3> wide;  // [wideunder] the places of the wide pieces among them
  for (int cz = cz0; cz <= cz1; ++cz)
    for (int cx = cx0; cx <= cx1; ++cx) {
      const PropCell& cell = propCells_[static_cast<size_t>(cz) * static_cast<size_t>(propCellsX_) + static_cast<size_t>(cx)];
      // (those still standing, and those another structure has taken already: this one stands over them too)
      for (const std::vector<uint32_t>* list : {&cell.ofMap, &cell.underfoot})
        for (uint32_t i : *list) {
          if (i >= props_.size()) continue;
          const PlacedProp& p = props_[i];
          if (!p.model || p.model->lods.empty() || p.model->lods[0].stream) continue;
          const float dx = p.world.m[0][3] - middle.x, dz = p.world.m[2][3] - middle.z;
          // ([simunder] how far its leaves reach round its root: a share of its own half width on the ground)
          const Vec3 b0 = p.model->boundsMin, b1 = p.model->boundsMax;
          const float sx = std::sqrt(p.world.m[0][0] * p.world.m[0][0] + p.world.m[1][0] * p.world.m[1][0] + p.world.m[2][0] * p.world.m[2][0]);
          const float sz = std::sqrt(p.world.m[0][2] * p.world.m[0][2] + p.world.m[1][2] * p.world.m[1][2] + p.world.m[2][2] * p.world.m[2][2]);
          const float half = std::max(std::max(std::fabs(b0.x), std::fabs(b1.x)) * sx, std::max(std::fabs(b0.z), std::fabs(b1.z)) * sz);
          if (i >= decorFrom_ && std::max((b1.x - b0.x) * sx, (b1.z - b0.z) * sz) > kUnderfootWidest) {  // [wideunder]
            wide.push_back({p.world.m[0][3], p.world.m[1][3], p.world.m[2][3]});
            continue;
          }
          const float leaf = std::min(half * kLeafShare, kLeafReachMost);
          if (std::fabs(dx * ax + dz * az) <= halfAcross + leaf && std::fabs(dx * fx + dz * fz) <= halfAlong + leaf) taken.push_back(i);
        }
    }
  if (!wide.empty())
    std::erase_if(taken, [&](uint32_t i) {
      if (i < decorFrom_) return false;
      const Mat4& w = props_[i].world;
      return std::any_of(wide.begin(), wide.end(), [&](const Vec3& at) {
        return std::fabs(at.x - w.m[0][3]) < 0.01f && std::fabs(at.y - w.m[1][3]) < 0.01f && std::fabs(at.z - w.m[2][3]) < 0.01f;
      });
    });
  for (uint32_t i : taken) {
    if (decorUnder_[i]++ > 0) continue;  // (out already, under another)
    const int c = props_[i].cell;
    UnlistProp(&props_[i], i, false);
    if (c >= 0) propCells_[static_cast<size_t>(c)].underfoot.push_back(i);
  }
}

// [simunder] A map's prop taken away under a structure, handed back (the game changes it): out of the count and of its
// square's list of those taken; the structures' own lists still name it, which ReleaseClearings then passes over.
void World::ForgetUnderfoot(uint32_t i) {
  auto under = decorUnder_.find(i);
  if (under == decorUnder_.end()) return;
  decorUnder_.erase(under);
  const int c = PropCellAt(props_[i].world);
  if (c < 0) return;
  std::vector<uint32_t>& list = propCells_[static_cast<size_t>(c)].underfoot;
  for (size_t k = 0; k < list.size(); ++k)
    if (list[k] == i) {
      list[k] = list.back();
      list.pop_back();
      break;
    }
}

// [mapfx] The map's looping effects started where they are not running (the first frame, and after the particles were
// cleared), at their height over the ground there, each looping for good (its LIFETIME -1).
void World::KeepMapEffects() {
  if (mapEffects_.empty() || !haveMap_) return;
  for (MapEffect& fx : mapEffects_) {
    if (fx.handle && particles.Running(fx.handle)) continue;
    const Vec3 at{fx.at.x, map.Height(fx.at.x, fx.at.z) + fx.at.y, fx.at.z};
    // (they are the map's own, and the game has no file of them: with the original effects too they are read from ours, or a
    // waterfall ends with no foam at its foot)
    const bool remasteredNow = particles.remastered;
    particles.remastered = true;
    fx.handle = particles.Start(fx.emitter, at, fx.turn, fx.scale, clock_);
    particles.remastered = remasteredNow;
    if (fx.handle) particles.SetParam(fx.handle, "LIFETIME", -1);
  }
}

// [standrows] (world.h)
static bool CheckStood() {
  static const bool on = getenv("MOHO64_DEBUG_STOOD") != nullptr;
  return on;
}

void World::BeginStand() {
  if (!standRows) stood_.clear();
  stoodNext_.clear();
  stoodAt_ = stoodCleared_ = 0;
  stoodWalk_ = !standRows;
}

void World::Stand(uint32_t id, const Model* model, Vec3 position, const Quat& orientation) {
  const bool levels = model->ok && lift.On();  // [lift]
  if (!standRows) {
    if (levels) LevelUnder(id, model, position, orientation);
    ClearUnderStructure(id, model, position, orientation);
    return;
  }
  const bool clears = clearUnderStructures && !props_.empty() && !propCells_.empty() && model->ok;  // (ClearUnderStructure's own)
  if (!levels && !clears) return;
  while (stoodAt_ < stood_.size() && stood_[stoodAt_].id < id) ++stoodAt_;
  Stood row;
  if (stoodAt_ < stood_.size() && stood_[stoodAt_].id == id) row = stood_[stoodAt_];
  row.id = id;
  if (CheckStood()) {
    static long long asked = 0, differ = 0;
    const auto levelled = levelled_.find(id);
    const auto clearing = clearings_.find(id);
    if ((row.level && (levelled == levelled_.end() || levelled->second.x != row.x || levelled->second.z != row.z)) ||
        (row.clearing && (clearing == clearings_.end() || &clearing->second != row.clearing)))
      if (++differ <= 20) printf("STOOD differs: structure %u\n", id);
    if (++asked % 100000 == 0) printf("STOOD %lld structures looked up both ways, %lld differ\n", asked, differ);
  }
  if (levels && !(row.level && row.x == position.x && row.z == position.z)) {
    LevelUnder(id, model, position, orientation);
    row.level = true, row.x = position.x, row.z = position.z;
  }
  if (!clears) {
    row.clearing = nullptr;  // (given back at the frame's end)
  } else {
    if (!row.clearing) {
      ClearUnderStructure(id, model, position, orientation);
      const auto own = clearings_.find(id);
      row.clearing = own == clearings_.end() ? nullptr : &own->second;
    }
    if (row.clearing) ++stoodCleared_;
  }
  stoodNext_.push_back(row);
}

void World::ReleaseClearings() {
  if (standRows) {
    stood_.swap(stoodNext_);
    // (each of the rows has one of its own and there are as many of them as there are at all: none is gone)
    const bool whole = !stoodWalk_ && stoodCleared_ == clearings_.size();
    if (whole && !CheckStood()) return;
    for (const Stood& row : stood_)
      if (row.clearing) row.clearing->stamp = frameStamp_;
    if (whole)
      for (const auto& c : clearings_)
        if (c.second.stamp != frameStamp_) printf("STOOD differs: structure %u is gone and was not missed\n", c.first);
  }
  for (auto it = clearings_.begin(); it != clearings_.end();) {
    if (it->second.stamp == frameStamp_) {
      ++it;
      continue;
    }
    for (uint32_t i : it->second.props) {
      auto under = decorUnder_.find(i);
      if (under == decorUnder_.end() || --under->second > 0) continue;
      decorUnder_.erase(under);
      const int c = PropCellAt(props_[i].world);
      if (c >= 0) {
        std::vector<uint32_t>& list = propCells_[static_cast<size_t>(c)].underfoot;
        for (size_t k = 0; k < list.size(); ++k)
          if (list[k] == i) {
            list[k] = list.back();
            list.pop_back();
            break;
          }
      }
      if (props_[i].model) ListProp(&props_[i], i, false);  // ([simunder] not one the game has taken away since)
    }
    it = clearings_.erase(it);
  }
}

void World::ChangeGround(const std::vector<FrameGroundChange>& changes) {
  // (the game's scripts lay a structure's ground flat a grid point at a time: the changes near each
  // other are sent to the ground in one rectangle, a few rectangles a frame instead of hundreds)
  struct Rect {
    int x0, z0, x1, z1;
  };
  if (!changes.empty()) SurroundBeforeHeights(false);
  std::vector<Rect> dirty;
  constexpr int kNear = 8;  // grid points apart that still join one rectangle
  for (const FrameGroundChange& c : changes) {
    // (the map's grid points, as the simulation keeps them: whole steps of the height scale)
    const int x0 = std::max(c.x0, 0), z0 = std::max(c.z0, 0), x1 = std::min(c.x1, map.width), z1 = std::min(c.z1, map.height);
    const int across = c.x1 - c.x0 + 1;
    if (x0 > x1 || z0 > z1 || across <= 0 || c.heights.size() < static_cast<size_t>(across) * static_cast<size_t>(c.z1 - c.z0 + 1)) continue;
    for (int z = z0; z <= z1; ++z)
      for (int x = x0; x <= x1; ++x) {
        const float h = c.heights[static_cast<size_t>(z - c.z0) * static_cast<size_t>(across) + static_cast<size_t>(x - c.x0)];
        map.heights[static_cast<size_t>(z) * static_cast<size_t>(map.width + 1) + static_cast<size_t>(x)] =
            static_cast<uint16_t>(std::clamp(lift.On() ? h / map.heightScale + static_cast<float>(lift.Raw(x, z)) : h / map.heightScale, 0.0f, 65535.0f));
      }
    bool joined = false;
    for (Rect& d : dirty)
      if (x0 <= d.x1 + kNear && x1 >= d.x0 - kNear && z0 <= d.z1 + kNear && z1 >= d.z0 - kNear) {
        d = {std::min(d.x0, x0), std::min(d.z0, z0), std::max(d.x1, x1), std::max(d.z1, z1)};
        joined = true;
        break;
      }
    if (!joined) dirty.push_back({x0, z0, x1, z1});
    ++groundChanges;
  }
  if (!dirty.empty()) ceilingOf_ = 0;  // [softbounce]
  for (const Rect& d : dirty) {
    // ([terraform] with the file's heights: the ground's stored normals follow the change, terrain.h's normalsFollow)
    terrain.HeightsChanged(d.x0, d.z0, d.x1, d.z1, FileHeights());
    // [lightshade] (the ground tables kept of lights that reach there are of the ground as it was)
    lights.GroundChanged(static_cast<float>(d.x0), static_cast<float>(d.z0), static_cast<float>(d.x1), static_cast<float>(d.z1));
  }
}

void World::SetHeights(int x0, int z0, int x1, int z1, const std::vector<uint16_t>& heights) {  // [sculpt]
  const size_t across = static_cast<size_t>(x1 - x0 + 1);
  if (!haveMap_ || x0 < 0 || z0 < 0 || x1 > map.width || z1 > map.height || x0 > x1 || z0 > z1 || heights.size() != across * static_cast<size_t>(z1 - z0 + 1)) return;
  SurroundBeforeHeights(x0 == 0 || z0 == 0 || x1 == map.width || z1 == map.height);
  // what stands there, with how high the ground under it was
  auto there = [&](float x, float z) { return x > static_cast<float>(x0 - 1) && z > static_cast<float>(z0 - 1) && x < static_cast<float>(x1 + 1) && z < static_cast<float>(z1 + 1); };
  auto ground = [&](float x, float z) { return map.Height(Clamp(x, 0, static_cast<float>(map.width)), Clamp(z, 0, static_cast<float>(map.height))); };
  std::vector<std::pair<size_t, float>> standing;
  for (size_t i = 0; i < props_.size(); ++i)
    if (props_[i].model && there(props_[i].world.m[0][3], props_[i].world.m[2][3])) standing.emplace_back(i, ground(props_[i].world.m[0][3], props_[i].world.m[2][3]));
  for (Figure& f : figures)
    if (there(f.position.x, f.position.z)) f.position.y -= ground(f.position.x, f.position.z);
  if (treeHeights_.size() == map.heights.size())  // [treeground] (by as much: what the game levelled there stays out of it)
    for (int z = z0; z <= z1; ++z)
      for (int x = x0; x <= x1; ++x) {
        const size_t at = static_cast<size_t>(z) * static_cast<size_t>(map.width + 1) + static_cast<size_t>(x);
        const int by = static_cast<int>(heights[static_cast<size_t>(z - z0) * across + static_cast<size_t>(x - x0)]) - map.heights[at];
        treeHeights_[at] = static_cast<uint16_t>(std::clamp(treeHeights_[at] + by, 0, 65535));
      }
  for (int z = z0; z <= z1; ++z)
    std::copy_n(heights.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(z - z0) * across), across,
                map.heights.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(z) * static_cast<size_t>(map.width + 1) + static_cast<size_t>(x0)));
  for (const auto& [i, was] : standing) {
    PlacedProp& p = props_[i];
    const float moved = ground(p.world.m[0][3], p.world.m[2][3]) - was;
    if (moved == 0) continue;
    p.world.m[1][3] += moved;
    if (p.cell >= 0) propCells_[static_cast<size_t>(p.cell)].changed = true;
  }
  for (const auto& [number, s] : overlayStanding_) {  // ([props] ours lean with the ground as it is now)
    if (s.outside || !there(s.prop.x, s.prop.z)) continue;
    props_[s.slot].world = OverlayPropWorld(s.prop, *s.model);
    if (props_[s.slot].cell >= 0) propCells_[static_cast<size_t>(props_[s.slot].cell)].changed = true;
  }
  for (Figure& f : figures)
    if (there(f.position.x, f.position.z)) f.position.y += ground(f.position.x, f.position.z);
  // [treeground] (a group whose origin stood still may have trees on what moved)
  for (int cz = std::max((z0 - 24) / static_cast<int>(kPropCell), 0); cz < propCellsZ_ && cz * static_cast<int>(kPropCell) <= z1 + 24; ++cz)
    for (int cx = std::max((x0 - 24) / static_cast<int>(kPropCell), 0); cx < propCellsX_ && cx * static_cast<int>(kPropCell) <= x1 + 24; ++cx)
      propCells_[static_cast<size_t>(cz) * static_cast<size_t>(propCellsX_) + static_cast<size_t>(cx)].changed = true;
  heightsSet_.push_back({x0, z0, x1, z1});
}

void World::SetPaint(const GroundPaint& paint, const PaintRect& samples) {  // [paint]
  if (!haveMap_) return;
  if (!painted_.Open()) {
    if (paint.Empty()) return;
    painted_.Begin(map, paint);
    paintSet_ = {0, 0, painted_.width - 1, painted_.height - 1};
    painted_.Lay(paint, paint.All());
    return;
  }
  paintSet_.Take(painted_.Lay(paint, samples));
}

// [props] (ground_props.h)
void World::SetOverlayProps(const OverlayProps& props) {
  if (!haveMap_) return;
  overlayProps_ = props;
  PlaceOverlayProps();
}

void World::RenewProp(const std::string& blueprint) {  // [rocks]
  const Model* model = models.Made(blueprint);
  if (!model) return;
  OverlayProps all = overlayProps_;
  std::erase_if(overlayProps_.placed, [&](const OverlayProp& p) { return overlayProps_.kinds[p.kind] == blueprint; });
  if (haveMap_) PlaceOverlayProps();
  rays.Forget(*model);
  models.Renew(blueprint);
  meshes.ModelsRenewed();
  overlayProps_ = std::move(all);
  if (haveMap_) PlaceOverlayProps();
}

void World::SetFigureParts(const std::string& unit, std::shared_ptr<const void> of, const std::vector<ScmVertex>& vertices, const std::vector<uint32_t>& indices, std::vector<ModelBone> bones,
                           const std::vector<uint32_t>& colors, const std::vector<uint32_t>& materials, const FigureBelts* belts) {  // [unitparts]
  FigureParts& parts = figureParts[unit];
  if (parts.model.ok) {
    rays.Forget(parts.model);
    device_->Destroy(parts.model.lods[0].vertices), device_->Destroy(parts.model.lods[0].indices);
    device_->Destroy(parts.colors), device_->Destroy(parts.materials);
    if (parts.belts.ok) rays.Forget(parts.belts), device_->Destroy(parts.belts.lods[0].vertices), device_->Destroy(parts.belts.lods[0].indices);
    meshes.ModelsRenewed();
  }
  if (parts.sheet && (!belts || belts->sheet != parts.sheet)) {
    device_->Destroy(parts.sheetColors), device_->Destroy(parts.sheetMaterials), device_->Destroy(parts.sheetNormals);
    parts.sheetColors = parts.sheetMaterials = parts.sheetNormals = {}, parts.sheet = nullptr;
  }
  parts.of = std::move(of), parts.model = parts.belts = Model(), parts.pose.clear(), parts.colors = parts.materials = {};
  const Model* wearer = models.Unit(unit);
  if (indices.empty() || vertices.empty() || !wearer->ok) return;
  auto texture = [this](const std::vector<uint32_t>& texels) {
    gfx::TextureDesc t;
    t.width = static_cast<int>(texels.size()), t.height = 1;
    t.data = texels.data(), t.dataSize = texels.size() * 4;
    return device_->CreateTexture(t);
  };
  parts.colors = texture(colors), parts.materials = texture(materials);
  auto build = [&](Model& m, const std::vector<ScmVertex>& vertices, const std::vector<uint32_t>& indices, ModelLod lod) {
  m.scale = wearer->scale;
  m.boundsMin = {1e30f, 1e30f, 1e30f}, m.boundsMax = m.boundsMin * -1.0f;
  for (const ScmVertex& v : vertices) {
    m.boundsMin = {std::min(m.boundsMin.x, v.position[0]), std::min(m.boundsMin.y, v.position[1]), std::min(m.boundsMin.z, v.position[2])};
    m.boundsMax = {std::max(m.boundsMax.x, v.position[0]), std::max(m.boundsMax.y, v.position[1]), std::max(m.boundsMax.z, v.position[2])};
  }
  lod.serial = NextLodSerial();
  gfx::BufferDesc vb;
  vb.stride = sizeof(ScmVertex);
  vb.size = static_cast<uint32_t>(vertices.size() * sizeof(ScmVertex));
  vb.data = vertices.data();
  lod.vertices = device_->CreateBuffer(vb);
  gfx::BufferDesc ib;
  ib.kind = gfx::BufferKind::Index;
  ib.stride = 4;
  ib.size = static_cast<uint32_t>(indices.size() * sizeof(uint32_t));
  ib.data = indices.data();
  lod.indices = device_->CreateBuffer(ib);
  lod.indexCount = static_cast<uint32_t>(indices.size()), lod.vertexCount = static_cast<uint32_t>(vertices.size()), lod.indexBytes = 4;
  lod.secondary = textures.White();
  lod.labPbr = true;
  lod.shaderName = wearer->lods[0].shaderName, lod.faction = wearer->lods[0].faction == 3 ? 0 : wearer->lods[0].faction;  // (a Seraphim's army colour lies in its colours' alpha; the parts' in their materials')
  m.lods.push_back(lod);
  m.ok = static_cast<bool>(lod.vertices) && static_cast<bool>(lod.indices) && lod.albedo && lod.specular && lod.normals;
  };
  parts.model.bones = std::move(bones);
  ModelLod plain;
  plain.albedo = parts.colors, plain.specular = parts.materials, plain.normals = textures.FlatNormal();
  build(parts.model, vertices, indices, plain);
  if (!belts || belts->indices.empty() || !belts->sheet) return;
  if (!parts.sheet) {  // [treads]
    parts.sheet = belts->sheet;
    auto sheet = [&](const std::vector<uint32_t>& texels) {
      std::vector<uint32_t> all = texels;
      gfx::TextureDesc t;
      t.width = parts.sheet->width, t.height = parts.sheet->height;
      size_t from = 0;
      for (int w = t.width, h = t.height; t.mips < 6 && w % 2 == 0 && h % 2 == 0; ++t.mips, w /= 2, h /= 2) {
        const size_t wide = static_cast<size_t>(w);
        for (size_t y = 0; y + 1 < static_cast<size_t>(h); y += 2)
          for (size_t x = 0; x + 1 < wide; x += 2) {
            const uint32_t k[4] = {all[from + y * wide + x], all[from + y * wide + x + 1], all[from + (y + 1) * wide + x], all[from + (y + 1) * wide + x + 1]};
            uint32_t out = 0;
            for (int c = 0; c < 32; c += 8) out |= ((((k[0] >> c) & 255) + ((k[1] >> c) & 255) + ((k[2] >> c) & 255) + ((k[3] >> c) & 255) + 2) / 4) << c;
            all.push_back(out);
          }
        from += wide * static_cast<size_t>(h);
      }
      t.data = all.data(), t.dataSize = all.size() * 4;
      return device_->CreateTexture(t);
    };
    parts.sheetColors = sheet(parts.sheet->colors), parts.sheetMaterials = sheet(parts.sheet->materials), parts.sheetNormals = sheet(parts.sheet->normals);
  }
  ModelLod strip;
  strip.albedo = parts.sheetColors, strip.specular = parts.sheetMaterials, strip.normals = parts.sheetNormals;
  strip.scrolling = true, strip.treadDepth = 0.007f;  // (as in a game: --tread-depth)
  parts.belts.bones = parts.model.bones, parts.belts.scrolls = true;
  build(parts.belts, belts->vertices, belts->indices, strip);
}

// [rocks] A player's own prop in the game: the open map's copy of it.
std::string World::OwnProp(const std::string& blueprint) const {
  if (ownPropsBeside.empty() || !blueprint.starts_with(kOwnProps)) return blueprint;
  const std::string name = blueprint.substr(sizeof kOwnProps - 1);
  for (const char* folder : {"env/takumi_props/", "overlay/takumi_props/"})
    if (vfs_->Exists(ownPropsBeside + folder + name)) return ownPropsBeside + folder + name;
  return blueprint;
}

bool World::LandThere(float x, float z) const {
  const float out = std::max({-x, -z, x - static_cast<float>(map.width), z - static_cast<float>(map.height)});
  return out <= 0 || (SurroundShown() && surround.Usable() && out < surround.Reach());
}

std::vector<World::MapPropPlace> World::MapPropsIn(float x0, float z0, float x1, float z1) const {
  std::vector<MapPropPlace> found;
  for (size_t i = 0; i < map.props.size() && i < props_.size(); ++i) {
    const Vec3& at = map.props[i].position;
    if (at.x >= x0 && at.z >= z0 && at.x <= x1 && at.z <= z1 && props_[i].model && !propsHidden_.count(static_cast<uint32_t>(i))) found.push_back({&map.props[i].blueprint, at.x, at.z});
  }
  if (x0 >= 0 && z0 >= 0 && x1 <= static_cast<float>(map.width) && z1 <= static_cast<float>(map.height)) return found;
  if (!OutsideReady()) return found;  // [edgelive] (another edge is drawn, or it is being read)
  for (size_t i = 0; i < surroundKind_.size(); ++i) {  // (ours come after them)
    const float x = surroundProps_[i].world.m[0][3], z = surroundProps_[i].world.m[2][3];
    if (x >= x0 && z >= z0 && x <= x1 && z <= z1 && !surroundHidden_.count(static_cast<uint32_t>(i))) found.push_back({&surroundKinds_[surroundKind_[i]], x, z});
  }
  return found;
}

float World::TreeLandHeight(float x, float z) const {  // [treeground]
  const float w = static_cast<float>(map.width), h = static_cast<float>(map.height);
  if (!(x >= 0 && z >= 0 && x <= w && z <= h) || treeHeights_.size() != map.heights.size()) return LandHeight(x, z);  // (no number too: LandHeight bears it)
  const int i = std::min(static_cast<int>(x), map.width - 1), j = std::min(static_cast<int>(z), map.height - 1);
  const float fx = x - static_cast<float>(i), fz = z - static_cast<float>(j);
  const uint16_t* row = treeHeights_.data() + static_cast<size_t>(j) * static_cast<size_t>(map.width + 1) + static_cast<size_t>(i);
  const uint16_t* next = row + map.width + 1;
  return ((row[0] * (1 - fx) + row[1] * fx) * (1 - fz) + (next[0] * (1 - fx) + next[1] * fx) * fz) * map.heightScale;
}

float World::LandHeight(float x, float z) const {
  const float w = static_cast<float>(map.width), h = static_cast<float>(map.height);
  const float out = std::max({-x, -z, x - w, z - h});
  if (out > 0 && SurroundShown() && surround.Usable() && out < surround.Reach()) return surround.HeightAt(x, z);
  return map.Height(Clamp(x, 0, w), Clamp(z, 0, h));
}

// Where one of ours stands: on the ground there, turned, leant with the slope by its tilt.
Mat4 World::OverlayPropWorld(const OverlayProp& p, const Model& model) const {
  const Vec3 slope = Normalize(Vec3{LandHeight(p.x - 1, p.z) - LandHeight(p.x + 1, p.z), 2, LandHeight(p.x, p.z - 1) - LandHeight(p.x, p.z + 1)});
  const Vec3 up = Normalize(Vec3{0, 1, 0} * (1 - p.tilt) + slope * p.tilt);
  const Vec3 side = Normalize(Cross(up, Vec3{std::sin(p.heading), 0, std::cos(p.heading)})), ahead = Cross(side, up);
  const float s = p.size * model.scale;
  const float y = LandHeight(p.x, p.z) - p.sink * (model.boundsMax.y - std::min(model.boundsMin.y, 0.0f)) * s;
  return {{{side.x * s, up.x * s, ahead.x * s, p.x}, {side.y * s, up.y * s, ahead.y * s, y}, {side.z * s, up.z * s, ahead.z * s, p.z}, {0, 0, 0, 1}}};
}

void World::SurroundChanged(uint32_t slot) {
  const int cell = surroundProps_[slot].cell;
  if (cell >= 0) surroundCells_[static_cast<size_t>(cell)].changed[SurroundLot(slot)] = true;
}

void World::SetPropLooks(const PropLooks& looks) {
  if (&looks != &propLooksGiven) propLooksGiven = looks;
  PropLooks all = looks;  // [texedit] (a prop's own colour also for what the season draws in its place)
  for (const auto& [name, look] : looks.by)
    if (name[0] == '/') {
      std::string drawn = terrain.SeasonOf().Prop(OwnProp(name + "_prop.bp"));
      for (char& c : drawn) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if (drawn.ends_with("_prop.bp")) all.by.try_emplace(drawn.substr(0, drawn.size() - 8), look);
    }
  rays.Recolour(models.SetPropLooks(all));
  const auto cover = looks.by.find("grass");
  (cover == looks.by.end() ? PropLook() : cover->second).Shader(grass.coverLook);
}

void World::PlaceOverlayProps() {
  overlayOutsideWaits_ = false;
  HideMapProps();
  if (overlayProps_.placed.empty() && overlayStanding_.empty()) return;
  std::vector<std::string> blueprints;
  for (const std::string& k : overlayProps_.kinds) blueprints.push_back(terrain.SeasonOf().Prop(k));
  if (overlayStanding_.empty()) models.PrefetchBlueprints(blueprints);
  std::vector<const Model*> kinds(blueprints.size(), nullptr);  // (looked up when the first of its kind stands)
  auto kind = [&](uint32_t k) {
    if (!kinds[k]) {
      kinds[k] = models.Blueprint(blueprints[k]);
      meshes.NoteFinish(kinds[k], blueprints[k], overlayProps_.kinds[k]);  // [m1finish]
    }
    return kinds[k];
  };
  // (gone, or changed: taken away)
  for (auto it = overlayStanding_.begin(); it != overlayStanding_.end();) {
    const OverlayStanding& s = it->second;
    const OverlayProp* p = overlayProps_.Find(it->first);
    if (p && *p == s.prop && kind(p->kind) == s.model) {
      ++it;
      continue;
    }
    if (s.outside) {
      SurroundChanged(s.slot);
      std::erase(surroundCells_[static_cast<size_t>(surroundProps_[s.slot].cell)].props[SurroundLot(s.slot)], s.slot);
      surroundProps_[s.slot] = {nullptr, Mat4::Identity()};
    } else {
      UnlistProp(&props_[s.slot], s.slot, false);
      props_[s.slot] = {nullptr, Mat4::Identity()};
    }
    overlaySlots_[s.outside].push_back(s.slot);
    it = overlayStanding_.erase(it);
  }
  for (const OverlayProp& p : overlayProps_.placed) {
    if (overlayStanding_.count(p.number)) continue;
    const bool outside = p.x < 0 || p.z < 0 || p.x > static_cast<float>(map.width) || p.z > static_cast<float>(map.height);
    if (outside && !OutsideReady()) {
      overlayOutsideWaits_ = true;
      continue;
    }
    const Model* model = kind(p.kind);
    if (!model->ok) continue;
    std::vector<PlacedProp>& list = outside ? surroundProps_ : props_;
    std::vector<uint32_t>& slots = overlaySlots_[outside];
    if (slots.empty()) {
      slots.push_back(static_cast<uint32_t>(list.size()));
      list.emplace_back();
    }
    const uint32_t slot = slots.back();
    slots.pop_back();
    list[slot] = {model, OverlayPropWorld(p, *model)};
    if (outside) ListSurroundProp(slot, &overlayCellOf_);
    else ListProp(&props_[slot], slot, false);
    overlayStanding_.emplace(p.number, OverlayStanding{p, model, outside, slot});
  }
  textures.DropFetched();
}

// The map's own that our overlay takes away: not listed in their squares (ListProp), whatever the simulation does with them.
void World::HideMapProps() {
  if (overlayProps_.gone.empty() && propsHidden_.empty() && surroundHidden_.empty()) return;
  auto place = [](float x, float z) {
    uint32_t bits[2];
    std::memcpy(&bits[0], &x, 4);
    std::memcpy(&bits[1], &z, 4);
    return static_cast<uint64_t>(bits[0]) << 32 | bits[1];
  };
  if (propsByPlace_.empty())
    for (size_t i = 0; i < map.props.size(); ++i) propsByPlace_.emplace(place(map.props[i].position.x, map.props[i].position.z), static_cast<uint32_t>(i));
  std::unordered_set<uint32_t> hidden, outside;
  std::unordered_set<uint64_t> places;
  for (const OverlayProps::Gone& g : overlayProps_.gone) {
    const auto [from, to] = propsByPlace_.equal_range(place(g.x, g.z));
    for (auto it = from; it != to; ++it)
      if (moho::Vfs::Normalize(map.props[it->second].blueprint) == overlayProps_.kinds[g.kind]) hidden.insert(it->second);
    if (from == to) places.insert(place(g.x, g.z));
  }
  if (!places.empty() && !OutsideReady()) overlayOutsideWaits_ = true;
  if (!places.empty())  // (the land outside: by their places alone)
    for (size_t i = 0; i < surroundKind_.size(); ++i)
      if (places.count(place(surroundProps_[i].world.m[0][3], surroundProps_[i].world.m[2][3]))) outside.insert(static_cast<uint32_t>(i));
  for (const uint32_t i : hidden)
    if (!propsHidden_.count(i) && i < props_.size()) UnlistProp(&props_[i], i, false);
  propsHidden_.swap(hidden);
  for (const uint32_t i : hidden)
    if (!propsHidden_.count(i) && i < props_.size()) ListProp(&props_[i], i, false);
  surroundHidden_.swap(outside);
  for (const auto* set : {&surroundHidden_, &outside})
    for (const uint32_t i : *set)
      if (surroundHidden_.count(i) != outside.count(i)) SurroundChanged(i);
}

// Does a ray meet a model's box, nearer than *far? Then *far is where.
bool World::MeetsBox(const Ray& ray, const Model& model, const Mat4& world, float* far) {
  Vec3 centre;
  float radius;
  Sphere(&model, world, &centre, &radius);
  const Vec3 to = centre - ray.origin;
  const float along = Dot(to, ray.direction);
  if (along < -radius || along > *far + radius || Dot(to, to) - along * along > radius * radius) return false;
  // (its box, in the model's own space)
  const Mat4 back = Inverse(world);
  auto into = [&back](Vec3 v, float w) {
    return Vec3{back.m[0][0] * v.x + back.m[0][1] * v.y + back.m[0][2] * v.z + back.m[0][3] * w, back.m[1][0] * v.x + back.m[1][1] * v.y + back.m[1][2] * v.z + back.m[1][3] * w,
                back.m[2][0] * v.x + back.m[2][1] * v.y + back.m[2][2] * v.z + back.m[2][3] * w};
  };
  const Vec3 o = into(ray.origin, 1), d = into(ray.direction, 0);
  float in = 0, out = *far + 2 * radius;
  for (const float* axis : {&o.x, &o.y, &o.z}) {
    const ptrdiff_t k = axis - &o.x;
    const float step = std::abs((&d.x)[k]) < 1e-9f ? 1e-9f : (&d.x)[k];
    const float a = ((&model.boundsMin.x)[k] - *axis) / step, b = ((&model.boundsMax.x)[k] - *axis) / step;
    in = std::max(in, std::min(a, b));
    out = std::min(out, std::max(a, b));
  }
  if (in > out || in >= *far + 0.5f) return false;
  *far = in;
  return true;
}
static void BoxCorners(const Model& model, const Mat4& m, Vec3 corners[8]) {
  for (int i = 0; i < 8; ++i) {
    const Vec3 p{i & 1 ? model.boundsMax.x : model.boundsMin.x, i & 2 ? model.boundsMax.y : model.boundsMin.y, i & 4 ? model.boundsMax.z : model.boundsMin.z};
    corners[i] = {m.m[0][0] * p.x + m.m[0][1] * p.y + m.m[0][2] * p.z + m.m[0][3], m.m[1][0] * p.x + m.m[1][1] * p.y + m.m[1][2] * p.z + m.m[1][3],
                  m.m[2][0] * p.x + m.m[2][1] * p.y + m.m[2][2] * p.z + m.m[2][3]};
  }
}

uint32_t World::OverlayPropAt(const Ray& ray, float far) const {
  uint32_t best = 0;
  for (const auto& [number, s] : overlayStanding_)
    if (MeetsBox(ray, *s.model, (s.outside ? surroundProps_ : props_)[s.slot].world, &far)) best = number;
  return best;
}

bool World::OverlayPropBox(uint32_t number, Vec3 corners[8]) const {
  const auto it = overlayStanding_.find(number);
  if (it == overlayStanding_.end()) return false;
  BoxCorners(*it->second.model, (it->second.outside ? surroundProps_ : props_)[it->second.slot].world, corners);
  return true;
}

// [ownmap]
const Mat4* World::OverlayPropPlace(uint32_t number) const {
  const auto it = overlayStanding_.find(number);
  return it == overlayStanding_.end() ? nullptr : &(it->second.outside ? surroundProps_ : props_)[it->second.slot].world;
}
const Model* World::FigureModel(const Figure& f) {
  if (!f.wreck) return models.Unit(f.unit, f.original);
  const Model* own = models.RemasteredWreck(f.unit);  // (as PropModel's)
  return own ? own : models.Wreck(models.Unit(f.unit), false);
}
Mat4 World::FigurePlace(const Figure& f, const Model& model) {
  const Model* unit = f.wreck ? models.Unit(f.unit) : nullptr;  // (a wreck's model has no size of its own: its prop gives it the unit's)
  return Mat4::FromTRS(f.position, Quat{0, std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)}, unit ? unit->scale : model.scale);
}
int World::StandingAt(const Ray& ray, float far) {
  int best = -1;
  for (size_t i = 0; i < standing.size(); ++i) {
    const Model* model = FigureModel(standing[i]);
    if (model && model->ok && MeetsBox(ray, *model, FigurePlace(standing[i], *model), &far)) best = static_cast<int>(i);
  }
  return best;
}
bool World::StandingBox(size_t which, Vec3 corners[8]) {
  const Model* model = which < standing.size() ? FigureModel(standing[which]) : nullptr;
  if (!model || !model->ok) return false;
  BoxCorners(*model, FigurePlace(standing[which], *model), corners);
  return true;
}

void World::AddCombat(FrameCombat&& combat) {
  hitsTaken += static_cast<int>(combat.hits.size());
  impactsTaken += static_cast<int>(combat.impacts.size());
  FrameCombat& p = combatPending_;
  p.hitsKept = combat.hitsKept;
  p.impactsKept = combat.impactsKept;
  p.healthKept = combat.healthKept;
  // (a host that never adds frames - a menu's picture - must not let them pile up without end)
  constexpr size_t kMost = 200000;
  if (p.hits.size() + combat.hits.size() > kMost || p.impacts.size() + combat.impacts.size() > kMost || p.health.size() + combat.health.size() > kMost) {
    p.hits.clear();
    p.impacts.clear();
    p.health.clear();
  }
  if (lift.On()) {  // [lift]
    for (FrameHit& h : combat.hits) lift.Raise(h.position);
    for (FrameImpact& i : combat.impacts) lift.Raise(i.position);
  }
  for (FrameHit& h : combat.hits) {
    if (h.killing && h.targetKind == 0) debris.Killed(h.target, h);  // [debrisstyle] (which death its baked set plays)
    p.hits.push_back(std::move(h));
  }
  for (FrameImpact& m : combat.impacts) p.impacts.push_back(std::move(m));
  for (const FrameHealth& h : combat.health) p.health.push_back(h);
}

// Moves what AddCombat gave whose beat the moment shown has reached into combat_, each list's order kept.
void World::TakeDueCombat(double shown) {
  auto take = [shown](auto& from, auto& to) {
    size_t kept = 0;
    for (size_t i = 0; i < from.size(); ++i) {
      if (static_cast<double>(from[i].tick) <= shown + 1e-6) to.push_back(std::move(from[i]));
      else if (kept != i) from[kept++] = std::move(from[i]);
      else ++kept;
    }
    from.resize(kept);
  };
  take(combatPending_.hits, combat_.hits);
  take(combatPending_.impacts, combat_.impacts);
  take(combatPending_.health, combat_.health);
  hitsShown += static_cast<int>(combat_.hits.size());
  impactsShown += static_cast<int>(combat_.impacts.size());
  combat_.hitsKept = combatPending_.hitsKept;
  combat_.impactsKept = combatPending_.impactsKept;
  combat_.healthKept = combatPending_.healthKept;
}

void World::AddPropEvents(const std::vector<FramePropEvent>& events) {
  for (const FramePropEvent& e : events) propEvents_.push_back(e);
  if (!lift.On()) return;
  // [lift] (with the ground exactly, as the map's own stand; what is made in the game, a wreck, leans with it too)
  for (size_t i = propEvents_.size() - events.size(); i < propEvents_.size(); ++i) {
    FramePropEvent& e = propEvents_[i];
    if (e.mapIndex >= 0) {
      e.position[1] += lift.Ground(e.position[0], e.position[2]);
      continue;
    }
    for (auto [place, turn] : {std::pair{e.position, e.orientation}, std::pair{e.posePosition, e.poseOrientation}}) {
      float up = 0;
      const Quat q = lift.Lean(place[0], place[2], 1, {turn[0], turn[1], turn[2], turn[3]}, &up);
      place[1] += up;
      turn[0] = q.x, turn[1] = q.y, turn[2] = q.z, turn[3] = q.w;
    }
  }
}

// [lift] (world.h, mapOverlay)
void World::OpenOverlay(const std::string& mapPath) {
  heightsFile_.clear();
  lift = GroundLift();
  levelled_.clear();
  stood_.clear();  // [standrows]
  painted_ = PaintedMasks();  // [paint]
  paintSet_ = {};
  overlayProps_ = OverlayProps();  // [props]
  overlayStanding_.clear();
  for (auto& slots : overlaySlots_) slots.clear();
  propsHidden_.clear();
  surroundHidden_.clear();
  propsByPlace_.clear();
  overlayCellOf_.clear();
  ownPropsBeside.clear();
  if (!mapOverlay || legacyMap || mapPath.empty()) return;  // [legacycampaign]
  if (overlayFrom.empty()) ownPropsBeside = moho::Vfs::Normalize(mapPath.substr(0, mapPath.find_last_of('/') + 1) + "x"), ownPropsBeside.pop_back();
  const std::string beside = mapPath.substr(0, mapPath.find_last_of('/') + 1) + "overlay/";
  std::string why;
  auto read = [&](const std::string& name) {  // ("": none)
    if (overlayFrom.empty()) return vfs_->ReadFile(beside + name).value_or(std::string());
    std::ifstream in(overlayFrom + "/" + name, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  };
  // [setonsastra] Astra's SETONS_R (World::astraMap) its heights, and with her light (setonsAstraLight) her materials, where
  // they are there beside the overlay's own: read in their place
  const bool astra = astraMap;
  auto readOr = [&](const char* name, const char* astraName) {
    if (astra) {
      std::string own = read(astraName);
      if (!own.empty()) {
        printf("render: the map's overlay: %s in place of %s (Astra's SETONS_R)\n", astraName, name);
        return own;
      }
    }
    return read(name);
  };
  const std::string materials = (setonsAstraLight ? readOr("materials.json", "materials_astra.json") : read("materials.json")), heights = readOr("heights.bin", "heights_astra.bin"), painted = read("paint.bin"), props = read("props.bin");
  if (!props.empty()) {  // [props] (placed with the map's own)
    const bool good = overlayProps_.Read(props, map.width, map.height, &why);
    for (std::string& k : overlayProps_.kinds) k = OwnProp(k);  // [rocks]
    if (good)
      printf("render: the map's overlay: %zu props of its own, %zu of the map's not drawn\n", overlayProps_.placed.size(), overlayProps_.gone.size());
    else
      fprintf(stderr, "render: the map's overlay: props.bin: %s (not used)\n", why.c_str());
  }
  if (!painted.empty()) {  // [paint] (its masks in the place of the map's own)
    GroundPaint paint;
    paint.Begin(map.width, map.height);
    if (!paint.Read(painted, &why)) {
      fprintf(stderr, "render: the map's overlay: paint.bin: %s (not used)\n", why.c_str());
    } else if (!paint.Empty()) {
      PaintedMasks masks;
      masks.Begin(map, paint);
      masks.Lay(paint, paint.All());
      map.maskLow = masks.Dds(false);
      map.maskHigh = masks.Dds(true);
      printf("render: the map's overlay: its ground's layers painted\n");
    }
  }
  if (!materials.empty()) {
    JsonValue json;
    if (ReadJson(materials, &json, &why)) {
      terrain.looks = ReadLayerLooks(json);
      planet = ReadPlanetLight(json["planet"]);
      SetPropLooks(ReadPropLooks(json["props"]));
      printf("render: the map's overlay: its ground's values and its planet's light\n");
    } else {
      fprintf(stderr, "render: the map's overlay: materials.json: %s (not used)\n", why.c_str());
    }
  }
  if (heights.empty()) return;
  moho::MapOverlay overlay;
  overlay.Begin(map.width, map.height, map.heights.data());
  if (!overlay.ReadHeightsFrom(heights, &why)) {
    fprintf(stderr, "render: the map's overlay: heights.bin: %s (the map's own ground is drawn)\n", why.c_str());
    return;
  }
  std::vector<int16_t> differences(map.heights.size(), 0);
  std::vector<uint16_t> ours = map.heights;
  HeightRect changed{map.width, map.height, 0, 0};
  size_t at = 0;
  for (int z = 0; z <= map.height; ++z)
    for (int x = 0; x <= map.width; ++x, ++at) {
      const int d = overlay.Difference(x, z);
      if (!d) continue;
      differences[at] = static_cast<int16_t>(d);
      ours[at] = static_cast<uint16_t>(ours[at] + d);  // (ReadHeights: the sum is in range)
      changed = {std::min(changed.x0, x), std::min(changed.z0, z), std::max(changed.x1, x), std::max(changed.z1, z)};
    }
  if (changed.x0 > changed.x1) return;
  heightsFile_.swap(map.heights);
  map.heights.swap(ours);
  lift.Begin(&map, std::move(differences));
  for (MapProp& p : map.props) p.position.y += lift.Ground(p.position.x, p.position.z);
  heightsSet_.push_back(changed);  // (the stored normals, which are the file's, brought to these heights by the first frame)
  printf("render: the map's overlay: its ground raised or lowered within %d, %d to %d, %d\n", changed.x0, changed.z0, changed.x1, changed.z1);
}

void World::Raise(std::vector<FrameEffectEvent>* events) const {
  if (!lift.On()) return;
  for (FrameEffectEvent& e : *events) {
    if (e.kind != FrameEffectEvent::Create) continue;
    lift.Raise(e.position);
    if (e.hasPosition2) lift.Raise(e.position2);
  }
}

void World::Raise(Frame* frame) {
  if (look == Look::Modern && effectsLook == EffectsLook::Remastered) padSeats.Apply(frame);  // [gateseat] (each host's frame passes here once)
  if (!lift.On()) return;
  for (FrameUnit& u : frame->units) {
    if (u.blueprint >= stances_.size()) stances_.resize(static_cast<size_t>(u.blueprint) + 1);
    Stance& s = stances_[u.blueprint];
    if (!s.known) {
      s.known = true;
      const std::string id = frame->blueprints && u.blueprint < frame->blueprints->size() ? (*frame->blueprints)[u.blueprint] : std::string();
      BpValue bp;
      if (!IsStructure(u.blueprint, id) && !id.empty() && dust.readBlueprint(id, &bp)) {
        s.leans = !(bp["Physics"]["StandUpright"].kind == BpValue::Bool && bp["Physics"]["StandUpright"].boolean);
        s.half = std::clamp(0.5f * static_cast<float>(std::min(bp["SizeX"].NumberOr(1), bp["SizeZ"].NumberOr(1))), 0.5f, 6.0f);
      }
    }
    float up = lift.At({u.position[0], u.position[1], u.position[2]});
    if (s.leans && (u.layer & (4 | 8)) == 0) {
      // (what stands on the ground, or is about to: an aircraft landing comes to lean over its last three units)
      const float over = u.position[1] - (map.Height(Clamp(u.position[0], 0, static_cast<float>(map.width)), Clamp(u.position[2], 0, static_cast<float>(map.height))) -
                                          lift.Ground(u.position[0], u.position[2]));
      const float share = Clamp(1 - over / 3, 0, 1);
      if (share > 0) {
        float corners = 0;
        const Quat was{u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]};
        const Quat q = Nlerp(was, lift.Lean(u.position[0], u.position[2], s.half, was, &corners), share);
        up += (corners - up) * share;
        u.orientation[0] = q.x, u.orientation[1] = q.y, u.orientation[2] = q.z, u.orientation[3] = q.w;
      }
    }
    u.position[1] += up;
  }
  for (FrameProjectile& p : frame->projectiles) {
    lift.Raise(p.position);
    if (p.hasPrevious) lift.Raise(p.previous);
  }
  for (FrameBeam& b : frame->beams) {
    lift.Raise(b.start);
    lift.Raise(b.end);
  }
  for (FrameEntity& e : frame->entities) lift.Raise(e.position);
  for (FramePlace& p : frame->places) lift.Raise(p.position);  // [movedhost]
}

// [lift] A building's ground laid level where the overlay slopes, the first frame it is listed: the simulation's is level there.
void World::LevelUnder(uint32_t id, const Model* model, Vec3 position, const Quat& orientation) {
  auto [it, fresh] = levelled_.try_emplace(id, position);
  if (!fresh && it->second.x == position.x && it->second.z == position.z) return;
  it->second = position;
  const Vec3 lo = model->boundsMin * model->scale, hi = model->boundsMax * model->scale;
  Vec3 across = Rotate(orientation, {1, 0, 0}), along = Rotate(orientation, {0, 0, 1});
  across.y = along.y = 0;
  const float halfAcross = std::max(std::fabs(lo.x), std::fabs(hi.x)), halfAlong = std::max(std::fabs(lo.z), std::fabs(hi.z));
  if (std::max(halfAcross, halfAlong) < 0.75f) return;  // (a wall's piece: each stands at its own height)
  GroundLift::Change c;
  if (!lift.Level(position, Normalize(across), Normalize(along), std::min(halfAcross, 12.0f) + 0.5f, std::min(halfAlong, 12.0f) + 0.5f, &c)) return;
  WorkUnits();  // [unitwork] (the units before it stood on the ground as it was)
  std::vector<uint16_t> heights;
  size_t i = 0;
  for (int z = c.z0; z <= c.z1; ++z)
    for (int x = c.x0; x <= c.x1; ++x, ++i)
      heights.push_back(static_cast<uint16_t>(std::clamp(map.heights[static_cast<size_t>(z) * static_cast<size_t>(map.width + 1) + static_cast<size_t>(x)] + c.moved[i], 0, 65535)));
  SetHeights(c.x0, c.z0, c.x1, c.z1, heights);
}

bool World::PileKind(const std::string& unitId) {  // [debrispile]
  debris.baked.files = vfs_;
  debris.baked.models = &models;
  debris.baked.heat = &heat;
  // ([debrishull] or a water structure's wreck: drawn as its hull without the thrown parts, those lying round it)
  return debris.baked.HasPile(unitId) || debris.baked.HullOf(unitId);
}

// The model of a prop as the simulation has it now: its blueprint's own, or the mesh a script set
// in its place. The game makes a burnt version of every mesh under the name "<mesh>_wreck": a dead
// unit's wreck is the prop DefaultWreckage with "/units/<id>/<id>_mesh_wreck", a burnt tree its
// own blueprint with its own mesh's wreck.
const Model* World::PropModel(const std::string& given, const std::string& mesh) {
  // [seasons] drawn by the season's blueprint where the season lists one (the simulation's events name the map's own)
  const std::string blueprint = terrain.SeasonOf().Prop(given);
  if (mesh.empty()) return models.Blueprint(blueprint);
  std::string low = mesh;
  for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (low.size() > 6 && low.compare(low.size() - 6, 6, "_wreck") == 0) {
    std::string of = blueprint;
    for (char& c : of) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (of.find("defaultwreckage") == std::string::npos) return models.Wreck(models.Blueprint(blueprint), true);
    const size_t slash = low.rfind('/');
    std::string id = low.substr(slash == std::string::npos ? 0 : slash + 1);
    const size_t end = id.rfind("_mesh_wreck");
    if (end != std::string::npos) id.resize(end);
    if (const Model* own = models.RemasteredWreck(id)) return own;  // (a remastered unit's own wreck, as painted)
    ModelNeeds();  // [tiershape] (after a lost device the kept wrecks are laid before anything else asks for a unit)
    return models.Wreck(models.Unit(id), false);
  }
  const Model* named = vfs_->Exists(moho::Vfs::Normalize(mesh + ".bp")) ? models.Blueprint(terrain.SeasonOf().Prop(mesh + ".bp")) : nullptr;
  return named && named->ok ? named : models.Blueprint(blueprint);
}

bool World::IsProp(uint32_t id) const {
  if (madeProps_.count(id) || recentProps_.count(id)) return true;
  for (const FramePropEvent& e : propEvents_)
    if (e.id == id) return true;
  return false;
}

// [wrecksseen] The switch or the focus army is another than the made props were last judged by: each one that stands,
// as the simulation last had it, is shown or held back by the rule as it is now.
void World::RefreshWrecksSeen() {
  if (wrecksOnceSeen == wrecksSeenWas_ && (!wrecksOnceSeen || focusArmy == wrecksFocusWas_)) return;
  wrecksSeenWas_ = wrecksOnceSeen;
  wrecksFocusWas_ = focusArmy;
  std::vector<FramePropEvent> again;
  for (const auto& [key, event] : propsKept_) {
    if ((key >> 32) != 0 || event.mapIndex >= 0 || event.kind == FramePropEvent::Destroy) continue;
    if (WreckShown(event.seenBy) == (heldProps_.count(event.id) != 0)) again.push_back(event);
  }
  std::sort(again.begin(), again.end(), [](const FramePropEvent& a, const FramePropEvent& b) { return a.tick != b.tick ? a.tick < b.tick : a.id < b.id; });
  propReveal_ = true;
  for (const FramePropEvent& event : again) ApplyPropEvent(event);
  propReveal_ = false;
}

// [treedown] Some of the game's missions have lone trees a little over the slope they stand on (0.16 to 0.9): down to the
// ground. One higher than that stands on something on purpose, one lower than a tenth is not seen to hang.
float World::TreeDown(const Mat4& world) const {
  if (!meshes.landAt) return 0;
  const float over = world.m[1][3] - std::max(meshes.landAt(world.m[0][3], world.m[2][3]), meshes.treesWade);
  return over > 0.1f && over < 1.5f ? -over * Standing(world) : 0;
}

// [treedown] How much of its lift a tree keeps as it falls: all to 45 degrees, none once it lies. From there on the simulation
// itself takes it down to the ground, by the same share (prop_motor.cpp, UpdateFall).
float World::Standing(const Mat4& world) {
  const float x = world.m[0][1], y = world.m[1][1], z = world.m[2][1], length = std::sqrt(x * x + y * y + z * z);
  if (length < 1e-6f) return 1;
  const float leans = std::acos(std::clamp(y / length, -1.0f, 1.0f));
  return 1 - std::clamp((leans - 0.785398185f) * 1.27323949f, 0.0f, 1.0f);
}

// [treeground] How far the tree at x, z was lifted in the map's group of trees it is of; 0: of none.
float World::LiftInGroup(float x, float z) {
  if (!meshes.landAt) return 0;
  constexpr float kSquare = 16;
  auto key = [](int cx, int cz) { return static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32 | static_cast<uint32_t>(cz); };
  if (!treeGroupsListed_) {  // (as the map opened: the group itself is gone by now, or goes with its trees' making)
    treeGroupsListed_ = true;
    for (size_t i = 0; i < propsAtOpen_.size(); ++i) {
      const PlacedProp& p = propsAtOpen_[i];
      if (p.model && p.model->treeGroup)
        treeGroups_[key(static_cast<int>(std::floor(p.world.m[0][3] / kSquare)), static_cast<int>(std::floor(p.world.m[2][3] / kSquare)))].push_back(static_cast<uint32_t>(i));
    }
  }
  float nearest = 0.05f * 0.05f;
  const PlacedProp* of = nullptr;
  const int cx = static_cast<int>(std::floor(x / kSquare)), cz = static_cast<int>(std::floor(z / kSquare));
  for (int dz = -1; dz <= 1; ++dz)
    for (int dx = -1; dx <= 1; ++dx) {
      const auto groups = treeGroups_.find(key(cx + dx, cz + dz));
      if (groups == treeGroups_.end()) continue;
      for (uint32_t i : groups->second) {
        const PlacedProp& p = propsAtOpen_[i];
        Vec3 centre;
        float radius;
        Sphere(p.model, p.world, &centre, &radius);
        if ((centre.x - x) * (centre.x - x) + (centre.z - z) * (centre.z - z) > radius * radius) continue;
        if (const float off = meshes.TreeAt(*p.model, p.world, x, z, nullptr); off < nearest) nearest = off, of = &p;
      }
    }
  if (!of) return 0;
  Vec4 foot;
  meshes.TreeAt(*of->model, of->world, x, z, &foot);
  float up = meshes.LiftOf(foot, of->world);
  // ([lift] the game made it on its own ground, and AddPropEvents has raised it by the overlay's where it stands; its group
  // was by the overlay's under its origin)
  if (lift.On()) up -= lift.Ground(x, z) - lift.Ground(of->world.m[0][3], of->world.m[2][3]);
  return std::fabs(up) < 0.02f ? 0 : up;
}

void World::ApplyPropEvent(const FramePropEvent& e) {
  const bool ofMap = e.mapIndex >= 0;
  if (e.kind == FramePropEvent::Pose) {  // [wreckpose] no change of the prop itself: one made earlier is given its pose
    auto kept = propsKept_.find(e.id);
    if (kept == propsKept_.end()) return;  // (gone meanwhile)
    kept->second.posed = true, kept->second.poseOwnPlace = e.poseOwnPlace, kept->second.pose = e.pose;  // (for a world made anew)
    std::memcpy(kept->second.posePosition, e.posePosition, sizeof e.posePosition);
    std::memcpy(kept->second.poseOrientation, e.poseOrientation, sizeof e.poseOrientation);
    TakeWreckPose(e);
    auto made = madeProps_.find(e.id);
    if (made != madeProps_.end() && made->second.model) {
      bool fits = true;
      for (const FrameBone& b : e.pose) fits = fits && b.bone < made->second.model->bones.size();
      made->second.posed = fits && !e.pose.empty() && !made->second.ownWreck;
      if (made->second.cell >= 0) propCells_[static_cast<size_t>(made->second.cell)].changed = true;  // (out of its group)
    }
    return;
  }
  if (e.kind == FramePropEvent::Seen) {  // [wrecksseen] more armies have seen it: one held back for that is laid now
    auto kept = ofMap ? propsKept_.end() : propsKept_.find(e.id);
    if (kept == propsKept_.end()) return;  // (gone meanwhile)
    kept->second.seenBy |= e.seenBy;
    if (heldProps_.count(e.id) && WreckShown(kept->second.seenBy)) {
      const FramePropEvent show = kept->second;  // (as its making, at the beat it was made: a wreck's age is by it)
      propReveal_ = true;
      ApplyPropEvent(show);
      propReveal_ = false;
    }
    return;
  }
  if (!propReveal_) {  // [scars] (remembered a little while: a flash made on it in the same beat is no explosion, IsProp)
    const double when = static_cast<double>(e.tick) * 0.1;
    recentProps_[e.id] = when;
    if (when > recentPruned_ + 5 || when < recentPruned_ - 5) {  // (those older than ten seconds forgotten, every five)
      recentPruned_ = when;
      for (auto it = recentProps_.begin(); it != recentProps_.end();) it = std::fabs(it->second - when) > 10 ? recentProps_.erase(it) : std::next(it);
    }
  }
  if (ofMap && static_cast<size_t>(e.mapIndex) >= props_.size()) return;
  if (!propReveal_) {  // [devicelost] (Keep) what the simulation last said of this prop, for a world made anew
    const uint64_t key = ofMap ? (1ull << 32) | static_cast<uint32_t>(e.mapIndex) : e.id;
    if (e.kind == FramePropEvent::Destroy && !ofMap) {
      propsKept_.erase(key);  // (one made in the game and gone again: nothing to say of it)
    } else {
      auto [it, fresh] = propsKept_.try_emplace(key);
      const uint32_t madeAt = it->second.tick, seenWas = it->second.seenBy;
      FramePropEvent poseWas;  // [wreckpose] (a change says nothing of the pose it was given: kept)
      const bool keepPose = !fresh && !e.posed && it->second.posed;
      if (keepPose) poseWas = std::move(it->second);
      it->second = e;
      if (keepPose) {
        it->second.posed = true, it->second.poseOwnPlace = poseWas.poseOwnPlace, it->second.pose = std::move(poseWas.pose);
        std::memcpy(it->second.posePosition, poseWas.posePosition, sizeof poseWas.posePosition);
        std::memcpy(it->second.poseOrientation, poseWas.poseOrientation, sizeof poseWas.poseOrientation);
      }
      // (one made in the game: told again as its making, at the beat it was made - a wreck's age is by it)
      if (!ofMap && e.kind != FramePropEvent::Destroy) {
        it->second.kind = FramePropEvent::Create;
        if (!fresh) it->second.tick = madeAt;
        if (!fresh && e.kind == FramePropEvent::Change) it->second.seenBy = seenWas;  // [wrecksseen] (a change says nothing of who saw it)
      }
    }
  }
  if (!ofMap) {  // [wrecksseen] one the viewer's army has not seen is held back: nothing of it in the world
    if (e.kind == FramePropEvent::Destroy) {
      if (heldProps_.erase(e.id)) {  // (never drawn: nothing to take away)
        wreckPoses_.erase(e.id);     // ([wreckpose] but for a pose it was given while held)
        return;
      }
    } else {
      const auto kept = propsKept_.find(e.id);
      if (kept != propsKept_.end() && !WreckShown(kept->second.seenBy)) {
        auto had = madeProps_.find(e.id);
        if (had != madeProps_.end()) {  // (it stood: the switch was put on, or the picture is for another army now)
          UnlistProp(&had->second, e.id, true);
          madeProps_.erase(had);
          pileProps_.erase(e.id);
        }
        heldProps_.insert(e.id);
        return;
      }
      heldProps_.erase(e.id);
    }
  }
  if (ofMap) ForgetUnderfoot(static_cast<uint32_t>(e.mapIndex));  // [simunder] (the game's change first: it is its prop)
  // (out of its square's list first; it is listed again where it is now)
  if (ofMap) {
    UnlistProp(&props_[static_cast<size_t>(e.mapIndex)], static_cast<uint32_t>(e.mapIndex), false);
  } else {
    auto had = madeProps_.find(e.id);
    if (had != madeProps_.end()) UnlistProp(&had->second, e.id, true);
  }
  if (e.kind == FramePropEvent::Destroy) {
    if (!ofMap && plantsReact) {  // [scars] a unit's wreck gone (reclaimed, shot to pieces): what burnt round it goes (PlantLife::Heal)
      auto had = madeProps_.find(e.id);
      if (had != madeProps_.end() && had->second.unitWreck && had->second.model) {
        Vec3 centre;
        float radius;
        Sphere(had->second.model, had->second.world, &centre, &radius);
        // (its death's burn, AddWreck's, and a margin for its fires' burns about it)
        plantLife.Heal(centre.x, centre.z, (0.3f + 1.4f * std::min(radius, 12.0f)) * 1.15f + 1.5f, static_cast<double>(e.tick) * 0.1);
      }
    }
    if (ofMap) props_[static_cast<size_t>(e.mapIndex)].model = nullptr;
    else madeProps_.erase(e.id), pileProps_.erase(e.id), wreckPoses_.erase(e.id);  // ([debrispile] its pile goes with it: ListPiles tells it no more; [wreckpose] and its pose)
    ++propsGone;
    return;
  }
  const Model* model = nullptr;
  if (ofMap && !mapLook.crests.empty() && static_cast<size_t>(e.mapIndex) < map.props.size()) {
    // [m1crest] a map prop drawn as a crest stays one when the game changes it (Prop.lua's lift at the start, a move), as
    // long as it is the same blueprint and not its wreck: its place in the map file decides, as when it was laid
    const MapProp& laid = map.props[static_cast<size_t>(e.mapIndex)];
    std::string mesh = e.mesh;
    for (char& c : mesh) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool wreck = mesh.size() > 6 && mesh.compare(mesh.size() - 6, 6, "_wreck") == 0;
    if (const std::string* crest = wreck || moho::Vfs::Normalize(e.blueprint) != moho::Vfs::Normalize(laid.blueprint) ? nullptr
                                       : mapLook.Crest(laid.blueprint, laid.position.x, laid.position.z))
      model = PropKindModel(models, meshes, mapLook, terrain.SeasonOf(), crest, laid.blueprint);
  }
  if (!model) model = PropModel(e.blueprint, e.mesh);
  PlacedProp placed{model && model->ok ? model : nullptr, Mat4::Identity()};
  if (placed.model) {
    placed.world = Mat4::FromTRS({e.position[0], e.position[1], e.position[2]}, Quat{e.orientation[0], e.orientation[1], e.orientation[2], e.orientation[3]}, model->scale);
    for (int row = 0; row < 3; ++row)
      for (int k = 0; k < 3; ++k) placed.world.m[row][k] *= e.scale[k];
  }
  if (ofMap) {
    placed.loneTree = props_[static_cast<size_t>(e.mapIndex)].loneTree;  // [treedown] (moved by the game, or falling: as it was)
    props_[static_cast<size_t>(e.mapIndex)] = placed;
    ListProp(&props_[static_cast<size_t>(e.mapIndex)], static_cast<uint32_t>(e.mapIndex), false);
  } else {
    PlacedProp& kept = madeProps_[e.id];
    // (hot metal: when it appeared, kept through its changes, and whether it is a unit's wreck: the game's
    // DefaultWreckage with the unit's "_mesh_wreck")
    const double born = kept.born >= 0 ? kept.born : static_cast<double>(e.tick) * 0.1;
    const bool hot = kept.hot, glowKnown = kept.glowKnown;  // ([fogglow] kept through its changes)
    float treeLift = kept.treeLift;
    // [treeground] a tree of a group broken up is made where the group had it: lifted as it was there, and so through its
    // changes (it falls, it sinks)
    if (e.kind == FramePropEvent::Create && placed.model && IsLoneTree(e.blueprint)) treeLift = LiftInGroup(e.position[0], e.position[2]);
    kept = placed;
    kept.born = born;
    kept.treeLift = treeLift;
    kept.hot = hot;
    // [wreckpose] the pose it was made with (or was given since: wreckPoses_ holds it), where its model has those bones
    TakeWreckPose(e);
    if (auto worn = wreckPoses_.find(e.id); worn != wreckPoses_.end() && kept.model) {
      bool fits = !worn->second.bones.empty();
      for (const FrameBone& b : worn->second.bones) fits = fits && b.bone < kept.model->bones.size();
      kept.posed = fits;
    }
    std::string low = e.blueprint + "|" + e.mesh;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    kept.wreck = low.find("defaultwreckage") != std::string::npos || low.find("_mesh_wreck") != std::string::npos;
    kept.unitWreck = low.find("defaultwreckage") != std::string::npos;  // [groundfix]
    // [debrispile] a unit's wreck whose kind has a baked set (its mesh "/units/<id>/<id>_mesh_wreck"): drawn as its pile
    kept.pile = false;
    if (kept.unitWreck && kept.model) {
      const size_t slash = low.rfind('/'), end = low.rfind("_mesh_wreck");
      const std::string unit = slash != std::string::npos && end != std::string::npos && end > slash ? low.substr(slash + 1, end - slash - 1) : std::string();
      kept.pile = !unit.empty() && PileKind(unit);
      if (kept.pile) pileProps_[e.id] = unit;
      // [wreckpose] (a remastered unit's own wreck model in ONE piece: its vertices on one bone, by the boxes round each
      // bone's part; one bound to several of the unit's bones takes the pose as a stock wreck does)
      if (!unit.empty() && models.RemasteredWreck(unit) == kept.model) {
        int parts = 0;
        for (const Model::BoneBox& box : kept.model->boneBoxes) parts += box.lo.x <= box.hi.x ? 1 : 0;
        kept.ownWreck = parts <= 1;
      }
    }
    if (!kept.pile) pileProps_.erase(e.id);
    if (kept.ownWreck) kept.posed = false;  // [wreckpose] (made as the wreck: as its artist left it)
    // [fogglow] (made now: whether its unit was ever seen; a change keeps what was decided)
    if (e.kind == FramePropEvent::Create && kept.unitWreck && kept.model && sight.On()) {
      Vec3 centre;
      float radius;
      Sphere(kept.model, kept.world, &centre, &radius);
      kept.glowKnown = WreckKnown(centre, radius, born);
    } else if (e.kind != FramePropEvent::Create) {
      kept.glowKnown = glowKnown;
    }
    // [plants] (a unit's fresh wreck: its death burnt the ground round it; a burnt tree's mesh is no unit's wreck. Only
    // where a death's explosion went off there just before: the map's own scenery wrecks the game makes as it starts,
    // or later, are old and burnt nothing)
    if (plantsReact && kept.model && e.kind == FramePropEvent::Create && low.find("defaultwreckage") != std::string::npos) {
      Vec3 centre;
      float radius;
      Sphere(kept.model, kept.world, &centre, &radius);
      bool died = false;
      for (const Blasts::Blast& b : blasts.Recent()) {
        const float dx = b.at.x - centre.x, dz = b.at.z - centre.z, reach = radius + b.size + 2;
        if (b.hot && b.born >= born - 6 && b.born <= born + 1 && dx * dx + dz * dz <= reach * reach) died = true;
      }
      if (died) plantLife.AddWreck(centre.x, centre.z, radius, born);
    }
    ListProp(&kept, e.id, true);
    if (hotOn_) HoldHot(e.id, &kept);
  }
  ++propsChanged;
}

// [plants] A prop the game moves beat by beat (a felled tree falls over in three to fifteen beats, and sinks away later:
// src/sim/prop_motor.cpp) is drawn between where the last beat left it and where the next beat has it (told already,
// not yet due), as the units are, instead of jumping ten times a second. Its square's group is filled anew each frame it
// moves; the next beat's change, when due, puts it exactly where the game has it.
void World::SmoothProps(double clock) {
  // (a matrix's rotation as a quaternion, its scale taken out of each column)
  auto turnOf = [](const Mat4& m, Vec3* scale) {
    Vec3 c[3];
    for (int k = 0; k < 3; ++k) {
      const Vec3 axis{m.m[0][k], m.m[1][k], m.m[2][k]};
      const float s = std::max(Length(axis), 1e-8f);
      (&scale->x)[k] = s;
      c[k] = axis * (1 / s);
    }
    Quat q;
    const float trace = c[0].x + c[1].y + c[2].z;
    if (trace > 0) {
      const float s = std::sqrt(trace + 1) * 2;
      q = {(c[1].z - c[2].y) / s, (c[2].x - c[0].z) / s, (c[0].y - c[1].x) / s, 0.25f * s};
    } else if (c[0].x > c[1].y && c[0].x > c[2].z) {
      const float s = std::sqrt(1 + c[0].x - c[1].y - c[2].z) * 2;
      q = {0.25f * s, (c[1].x + c[0].y) / s, (c[2].x + c[0].z) / s, (c[1].z - c[2].y) / s};
    } else if (c[1].y > c[2].z) {
      const float s = std::sqrt(1 + c[1].y - c[0].x - c[2].z) * 2;
      q = {(c[1].x + c[0].y) / s, 0.25f * s, (c[2].y + c[1].z) / s, (c[2].x - c[0].z) / s};
    } else {
      const float s = std::sqrt(1 + c[2].z - c[0].x - c[1].y) * 2;
      q = {(c[2].x + c[0].z) / s, (c[2].y + c[1].z) / s, 0.25f * s, (c[0].y - c[1].x) / s};
    }
    return q;
  };
  for (const FramePropEvent& e : propEvents_) {
    const double due = static_cast<double>(e.tick) * 0.1;
    if (due - clock > 0.1 + 1e-6) break;  // (the list is in the beats' order: only the next beat's)
    if (e.kind != FramePropEvent::Change) continue;
    PlacedProp* p = nullptr;
    if (e.mapIndex >= 0) {
      if (static_cast<size_t>(e.mapIndex) < props_.size()) p = &props_[static_cast<size_t>(e.mapIndex)];
    } else {
      auto made = madeProps_.find(e.id);
      if (made != madeProps_.end()) p = &made->second;
    }
    if (!p || !p->model) continue;
    // (where the last beat left it: kept the first frame it is drawn toward this beat, before it is moved)
    const int64_t key = e.mapIndex >= 0 ? e.mapIndex : -1 - static_cast<int64_t>(e.id);
    PropBeat& last = propBeats_[key];
    if (last.tick != e.tick) last = {e.tick, p->world};
    Mat4 next = Mat4::FromTRS({e.position[0], e.position[1], e.position[2]}, Quat{e.orientation[0], e.orientation[1], e.orientation[2], e.orientation[3]},
                              p->model->scale);
    for (int row = 0; row < 3; ++row)
      for (int k = 0; k < 3; ++k) next.m[row][k] *= e.scale[k];
    const float t = static_cast<float>(std::clamp(1 - (due - clock) / 0.1, 0.0, 1.0));
    Vec3 scaleA, scaleB;
    const Quat a = turnOf(last.at, &scaleA), b = turnOf(next, &scaleB);
    // (a step too small to see - sinking away, a hundredth of a unit a beat - is left to the beats: its square's group
    // would be filled anew every frame for nothing)
    const float turned = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
    const float dx = next.m[0][3] - last.at.m[0][3], dy = next.m[1][3] - last.at.m[1][3], dz = next.m[2][3] - last.at.m[2][3];
    if (turned > 0.99999f && dx * dx + dy * dy + dz * dz < 0.05f * 0.05f) continue;
    Mat4 now = Mat4::FromTRS({last.at.m[0][3] + (next.m[0][3] - last.at.m[0][3]) * t, last.at.m[1][3] + (next.m[1][3] - last.at.m[1][3]) * t,
                              last.at.m[2][3] + (next.m[2][3] - last.at.m[2][3]) * t},
                             Nlerp(a, b, t));
    const Vec3 scale = scaleA + (scaleB - scaleA) * t;
    for (int row = 0; row < 3; ++row)
      for (int k = 0; k < 3; ++k) now.m[row][k] *= (&scale.x)[k];
    p->world = now;
    if (p->cell >= 0) propCells_[static_cast<size_t>(p->cell)].changed = true;
  }
  for (auto it = propBeats_.begin(); it != propBeats_.end();)  // (those long done)
    it = static_cast<double>(it->second.tick) * 0.1 < clock - 1 ? propBeats_.erase(it) : std::next(it);
}

// [tiershape] (2026-12-28: set first by WatchWear, in the first frame drawn, after that frame had asked for the next tiers' models: those were
// made ahead without their shapes, fitted nothing and were made again in a frame, 4 to 9 ms each; and what the session's thread made had none)
void World::ModelNeeds() {
  if (unitScars) models.hitShapes = true;  // (models loaded from now on keep their triangles for where hits lie)
  if (unitGrime || unitDamage) models.wearArt = true;  // [grime] (and their wear art: unit_grime.h)
  models.TellPlain();  // [unitslive]
}

void World::WatchWear(const Frame& frame) {
  wear.DropReady();  // [manyunits]
  wear.threads = unitThreads;
  wear.scars = unitScars;
  wear.snow = unitSnow;
  wear.dirt = unitDirt;  // [unit dirt]
  wear.grime = unitGrime, wear.damage = unitDamage;  // [grime]
  ModelNeeds();
  if (look != Look::Modern || !(unitScars || unitSnow || unitDirt || unitGrime || unitDamage)) return;
  const bool weather = timeOfDay >= 0;  // (the weather is only there with a time of day)
  auto modelOf = [&](uint32_t blueprint, bool make) -> const Model* {
    if (!frame.blueprints || blueprint >= frame.blueprints->size() || (*frame.blueprints)[blueprint].empty()) return nullptr;
    // (the models the units are drawn with, as AddFrame makes them; one made here only for a unit hit before it is drawn)
    if (!make && (blueprint >= unitModels_.size() || !unitModels_[blueprint].known)) return nullptr;
    const Model* m = Known(unitModels_, blueprint, frame.blueprints->size(), [&] { return models.Unit((*frame.blueprints)[blueprint]); });
    return m && m->ok ? m : nullptr;
  };
  wear.frostLying = weather ? snowLying : 0.0f, wear.groundWet = weather ? wet : 0.0f;  // [grime]
  if (unitScars || unitSnow || unitGrime || unitDamage) wear.Watch(frame, clock_, weather ? snow : 0.0f, weather ? snowLying : 0.0f, modelOf);
  if (unitDirt || unitGrime) {  // [unit dirt] each unit's wetness, mud and dust, by the ground under it and the weather (unit_wear.h; [grime] its grime's too)
    if (!wear.HasGround() && haveMap_) {
      float kinds[10][6];
      for (int i = 0; i < 10; ++i) std::copy(terrain.LayerKind(i), terrain.LayerKind(i) + 6, kinds[i]);
      wear.SetGround(map, kinds);
    }
    UnitWear::DirtWeather w;
    if (weather) {
      w.rain = rain;
      w.wet = wet;
      w.snowLying = snowLying;
      // (the sun on it: by day, as much as the clouds let through)
      const float cover = std::max({cloudCover, SetIn(rain) * (0.8f + 0.2f * rain), SetIn(snow) * 0.75f, fog * 0.6f});  // ([onset])
      w.sun = std::clamp(skyLight.daylight, 0.0f, 1.0f) * (1 - std::clamp(cover, 0.0f, 1.0f));
    } else {
      w.sun = 0.6f;  // (the map's own light: a fair day)
    }
    w.waterLevel = haveMap_ && map.water.present ? map.water.elevation : -1e9f;
    w.pace = unitDirtPace;
    wear.Dirt(frame, clock_, w, modelOf);
  }
  // where much snow fell off a unit at once: a puff of it (the game's own snowy kick-up)
  std::vector<Vec4> puffs;
  wear.TakePuffs(&puffs);
  for (const Vec4& p : puffs)
    if (!OutsidePlayable(p.x, p.z)) {
      particles.Start(kSnowPuffClumps, {p.x, p.y, p.z}, Quat{}, p.w);
      particles.Start(kSnowPuffCloud, {p.x, p.y, p.z}, Quat{}, p.w * 0.6f);
    }
}

// [rockhits] The map's rocks (rock_hits.h: by their blueprints' names), found the first time rockHits is on for a map.
void World::MakeRocks() {
  rocks.Begin(props_.size());
  for (size_t i = 0; i < props_.size() && i < map.props.size(); ++i)
    if (props_[i].model && RockHits::IsRock(map.props[i].blueprint, props_[i].model)) rocks.Add(static_cast<uint32_t>(i), props_[i].model, props_[i].world);
  rocks.Finish(static_cast<float>(map.width), static_cast<float>(map.height));
  printf("render: rock hits: %zu of the map's %zu props are rocks\n", rocks.Count(), props_.size());
}

// [rockhits] A hit that may have struck rocks (world.h): the rocks it touches scarred (RockHits::Hit), each thrown chips of its
// own stone and a puff of rock dust, as the budgets allow; a rock scarred for the first time taken out of its group.
void World::RockHit(Vec3 at, float size, Vec3 way) {
  if (!rocksNow_ || !rocks.Made()) return;
  // (told twice at one moment of the game's - a shot's impact and the blast the game makes of it - it acts once, by the larger)
  if (clock_ != rockHitsClock_) {
    rockHitsClock_ = clock_;
    rockHitsNow_.clear();
  }
  for (const Vec4& h : rockHitsNow_)
    if (h.w >= size && Length(Vec3{h.x, h.y, h.z} - at) < 1.0f) return;
  rockHitsNow_.push_back({at.x, at.y, at.z, size});
  std::vector<RockHits::Touched> touched;
  if (!rocks.Hit(at, size, clock_, &touched, way)) return;
  const float s = std::clamp(size, 0.15f, 3.0f);
  for (const RockHits::Touched& t : touched) {
    if (t.prop >= props_.size() || !props_[t.prop].model || props_[t.prop].cell < 0) continue;  // (gone, or under a structure)
    if (t.fresh) propCells_[static_cast<size_t>(props_[t.prop].cell)].changed = true;  // (its group filled anew without it)
    // chips: more and larger for a larger hit, small, none larger than a sixth of a small rock
    const int chips = rocks.TakeChips(std::min(static_cast<int>(std::lround((2 + 4 * std::sqrt(s)) * t.strength)), 12), clock_);
    if (chips > 0) debris.Chip(t.model, t.at, t.out, chips, std::min(0.04f + 0.04f * std::sqrt(s), t.across * 0.15f), t.strength);
    // a puff of rock dust where it was struck
    if (rocks.TakeDust(clock_))
      particles.Start(size < 0.8f ? rocks.dustSmall : rocks.dustLarge, t.at, Quat{}, std::clamp(0.6f + 0.5f * s, 0.6f, 2.2f) * (0.6f + 0.4f * t.strength));
  }
}

// [debrispile] The wrecks drawn as their piles (pileProps_, PlacedProp::pile): with the debris on and the modern look each told
// to the baked debris every frame (it draws it, matched to its death: baked_debris.h; one no longer told is gone), else each
// drawn as its model on its own (a hot one with its heat, hotProps_). The game's prop is the same either way.
void World::ListPiles() {
  const bool before = meshes.addingScenery;
  meshes.addingScenery = true;  // (as the scenery's groups)
  for (auto it = pileProps_.begin(); it != pileProps_.end();) {
    auto made = madeProps_.find(it->first);
    if (made == madeProps_.end() || !made->second.pile || !made->second.model) {
      it = pileProps_.erase(it);
      continue;
    }
    const PlacedProp& p = made->second;
    if (pilesNow_) {
      const Mat4& m = p.world;
      const float yaw = std::atan2(m.m[0][2], m.m[2][2]);  // (its heading: where its front, the model's z, looks)
      const float scale = Length(Vec3{m.m[0][0], m.m[1][0], m.m[2][0]});
      debris.baked.Wreck(it->first, it->second, {m.m[0][3], m.m[1][3], m.m[2][3]}, Quat{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)}, scale, p.born);
      // [debrishull] (a water structure: its hull stands as its wreck, in the paint's burnt grey)
      if (const Model* hull = debris.baked.HullOf(it->second)) meshes.Add(hull, p.world, {0.3f, 0.3f, 0.3f});
    } else if (!p.hot) {
      // ([wreckpose] the piles off: its model, with the pose it keeps)
      const WreckPose* worn = nullptr;
      Mat4 wornWorld = p.world;
      Pose wornPose;
      if (WreckPosed(it->first, p, &worn, &wornWorld)) {
        wornPose.now = wornPose.next = worn->bones.data();
        wornPose.nowCount = wornPose.nextCount = worn->bones.size();
        ++posedWrecks_;
      }
      meshes.Add(p.model, wornWorld, {1, 1, 1}, 1, worn ? &wornPose : nullptr);
    }
    ++it;
  }
  meshes.addingScenery = before;
}

// [wreckpose] (world.h) The pose is worn where the switch is on, the wreck has one, and every bone it names is one of
// the model's (a remastered unit's own painted wreck may be one piece without the unit's bones: it keeps its rest).
bool World::WreckPosed(uint32_t id, const PlacedProp& prop, const WreckPose** pose, Mat4* world) const {
  if (!wreckPoses || !prop.posed || !prop.model) return false;
  auto worn = wreckPoses_.find(id);
  if (worn == wreckPoses_.end() || worn->second.bones.empty()) return false;
  *pose = &worn->second;
  if (worn->second.ownPlace) {  // (where its unit stood when it died, sized as the prop is)
    // [wrecksunk] (Chris's test of 18 November: "Dead ships have a silhouette of how they look when normal") But no higher
    // than the prop itself lies: a ship dies at the surface and its wreck is made on the sea's bed once it has sunk, so
    // the place its unit died at is the surface - the wreck stood there whole and level, with its shadow on the sea,
    // above the place it had sunk to. Where the prop lies lower than the unit died (by more than a quarter of a unit),
    // the wreck is drawn at the prop's height, in its pose.
    Vec3 where = worn->second.at;
    if (prop.world.m[1][3] < where.y - 0.25f) where.y = prop.world.m[1][3];
    Mat4 at = Mat4::FromTRS(where, worn->second.turn, 1.0f);
    for (int row = 0; row < 3; ++row)
      for (int k = 0; k < 3; ++k) {
        const float size = Length(Vec3{prop.world.m[0][k], prop.world.m[1][k], prop.world.m[2][k]});
        at.m[row][k] *= size;
      }
    *world = at;
  }
  return true;
}

// [wreckpose] The pose an event brings (its making's, or a Pose told on its own), kept by the prop's id.
void World::TakeWreckPose(const FramePropEvent& e) {
  if (!e.posed || e.mapIndex >= 0) return;
  WreckPose& worn = wreckPoses_[e.id];
  worn.bones = e.pose;
  worn.ownPlace = e.poseOwnPlace;
  worn.at = {e.posePosition[0], e.posePosition[1], e.posePosition[2]};
  worn.turn = Quat{e.poseOrientation[0], e.poseOrientation[1], e.poseOrientation[2], e.poseOrientation[3]};
}

// Hot metal (hot_metal.h): a fresh wreck is held out of its square's group of still scenery while it glows (the group's
// instances are kept from frame to frame; a hot wreck's heat changes every frame), and added on its own with its heat
// (Begin); once it has cooled, or hot metal is switched off, it goes back into the group.
void World::HoldHot(uint32_t id, PlacedProp* prop) {
  // ([fogglow] nor one the game makes as it starts, its own scenery's wrecks at its first second: they are old, and glowed
  // round the map for the first minute)
  if (!hotOn_ || prop->hot || !prop->wreck || !prop->model || prop->born < 1.0) return;
  Vec3 centre;
  float radius;
  Sphere(prop->model, prop->world, &centre, &radius);
  if (clock_ - prop->born >= static_cast<double>(heat.WreckSeconds(radius)) || UnderWater(centre, radius)) return;
  prop->hot = true;
  if (prop->cell >= 0) propCells_[static_cast<size_t>(prop->cell)].changed = true;
  hotProps_.push_back(id);
}

void World::UpdateHotProps() {
  if (hotOn_ && !hotBefore_)  // (just switched on: the wrecks of the last minutes that still glow)
    for (auto& made : madeProps_) HoldHot(made.first, &made.second);
  if (!hotOn_ && hotBefore_) heat.Off(&particles);
  for (size_t i = 0; i < hotProps_.size();) {
    auto made = madeProps_.find(hotProps_[i]);
    bool keep = false;
    if (made != madeProps_.end()) {
      PlacedProp& p = made->second;
      if (hotOn_ && p.hot && p.model) {
        Vec3 centre;
        float radius;
        Sphere(p.model, p.world, &centre, &radius);
        keep = clock_ - p.born < static_cast<double>(heat.WreckSeconds(radius)) && !UnderWater(centre, radius);
      }
      if (!keep && p.hot) {
        p.hot = false;
        if (p.cell >= 0) propCells_[static_cast<size_t>(p.cell)].changed = true;
      }
    }
    if (keep) {
      ++i;
    } else {
      hotProps_[i] = hotProps_.back();
      hotProps_.pop_back();
    }
  }
  hotBefore_ = hotOn_;
}

// [fogglow] Was the unit a wreck made here at `born` belongs to ever seen by the army the picture is for: a death told
// near it (within its size and a little) up to a minute before. None found (a wreck the game made otherwise): not known.
bool World::WreckKnown(Vec3 centre, float radius, double born) const {
  const float reach = radius + 3;
  for (const KnownDeath& d : deaths_) {
    const float dx = d.at.x - centre.x, dz = d.at.z - centre.z;
    if (d.when <= born + 1 && born - d.when < 60 && dx * dx + dz * dz <= reach * reach && d.known) return true;
  }
  return false;
}

// [fogglow] A hot wreck glows (its heat, its light, its smoke) where the army knew its unit, or where it sees now.
bool World::GlowShown(const PlacedProp& p, Vec3 centre) const {
  if (p.glowKnown || !haveMap_ || !sight.On()) return true;
  return sight.SeenAt(centre.x / static_cast<float>(map.width), centre.z / static_cast<float>(map.height));
}

// (a wreck that lies under the water - a ship's on the bottom - is quenched: it does not glow)
bool World::UnderWater(Vec3 centre, float radius) const {
  return haveMap_ && map.water.present && centre.y + radius * 0.3f < map.water.elevation;
}

void World::Sphere(const Model* model, const Mat4& world, Vec3* centre, float* radius) {
  const Vec3 mid = (model->boundsMin + model->boundsMax) * 0.5f;
  const Vec4 c = world * Vec4{mid.x, mid.y, mid.z, 1};
  *centre = {c.x, c.y, c.z};
  const float scale = std::sqrt(world.m[0][0] * world.m[0][0] + world.m[1][0] * world.m[1][0] + world.m[2][0] * world.m[2][0]);
  *radius = Length(model->boundsMax - model->boundsMin) * 0.5f * scale;
}

const Vec3* World::WreckHeat(uint32_t key, const Model* model, const Mat4& at) {
  if (!hotOn_ || !model || !model->ok) return nullptr;
  Vec3 centre;
  float radius;
  Sphere(model, at, &centre, &radius);
  const float age = static_cast<float>(clock_ - heat.FirstSeen(key)), seconds = heat.WreckSeconds(radius);
  if (age >= seconds || UnderWater(centre, radius)) return nullptr;
  if (!sidePicture && !extraView) heat.Glowing((uint64_t{1} << 40) | key, centre, radius, age, seconds, true);
  heatTint_ = HotMetal::Tint(age, seconds);
  return &heatTint_;
}

// Whose a shield's mesh is (effect_files.h, MeshFaction)
std::string World::MeshFaction(const std::string& mesh) { return render::MeshFaction(mesh); }

World::EntityMesh& World::EntityMeshOf(const Frame& frame, uint32_t mesh) {
  if (mesh >= entityMeshes_.size()) entityMeshes_.resize(std::max(frame.blueprints->size(), static_cast<size_t>(mesh) + 1));
  EntityMesh& e = entityMeshes_[mesh];
  if (!e.known) {
    const std::string& name = (*frame.blueprints)[mesh];
    const std::string path = moho::Vfs::Normalize(name);
    e.known = true;
    e.section = path.find("shieldsection") != std::string::npos;
    e.uefShell = path.find("/effects/entities/shield01/") != std::string::npos;
    e.faction = MeshFaction(name);
  }
  return e;
}

void World::WatchDeaths(const Frame& frame, const std::vector<Vec3>& armyColors) {
  // (a frame without units says nothing of deaths: the effects stand hands the world its frame without them, as it
  // draws them itself, and its units here)
  if (!blastDebris || look != Look::Modern) debrisWarm_ = false;  // [groundfix]
  if (!blastDebris || look != Look::Modern || !haveMap_ || sidePicture || frame.units.empty()) return;
  // [groundfix] where each kind of unit's paint glows, read ahead on the debris's own thread (Debris::Warm): the kinds
  // drawn from now on as AddFrame first makes their models, and those made already as the debris is switched on
  debris.files = vfs_;
  // [bakeddebris] (a unit's baked set: its files, its model, the hot metal's time, the ground it lies on)
  debris.baked.files = vfs_;
  debris.baked.models = &models;
  debris.baked.heat = &heat;
  debris.baked.groundHeight = debris.groundHeight;
  if (!debrisWarm_) {
    debrisWarm_ = true;
    for (const KnownModel& k : unitModels_)
      if (k.known && k.model) debris.Warm(k.model);
  }
  debris.Watch(frame, clock_, [this](const std::string& id) { return models.UnitTogether(id); },  // [freshkinds] (as in TakeSites)
               [&](uint32_t army) { return armyColors.empty() ? Vec3{0.6f, 0.6f, 0.6f} : armyColors[army % armyColors.size()]; }, &blasts);
}

// [freshkinds] (world.h; it was AddFrame's own, after the effects: a kind whose first sight was its building site had its files read
// one after another by the effects, 200 ms in one frame for a battleship)
void World::ReadFreshKinds(const Frame& frame) {
  if (!frame.blueprints || frame.units.empty()) return;
  freshKindsOf_ = frame.units.data();
  CpuTimes::Part("units seen first: their files read ahead");
  std::vector<std::string> fresh;
  for (const FrameUnit& u : frame.units) {
    if (!u.Seen() || u.blueprint >= frame.blueprints->size() || (u.blueprint < unitModels_.size() && unitModels_[u.blueprint].known)) continue;
    if (OutsidePlayable(u.position[0], u.position[2])) continue;  // (AddFrame makes no model for it: it would be read again each frame)
    const std::string& id = (*frame.blueprints)[u.blueprint];
    if (!id.empty() && std::find(fresh.begin(), fresh.end(), id) == fresh.end()) fresh.push_back(id);
  }
  ModelNeeds();
  for (const std::string& id : fresh) kindsSeen_.insert(id);  // [unitslive]
  if (!fresh.empty()) models.Prefetch(fresh);
  if (readAhead)  // [hitches] (what each new kind upgrades to, made ahead: ModelCache::ReadAheadUpgrade)
    for (const std::string& id : fresh) models.ReadAheadUpgrade(id);
}

void World::TellBuilds(const Frame& frame) {
  // [aeonbuild] what is under construction, for the Aeon's pools (AeonPoolLeft); an inset's frame is the first view's own again
  if (extraView || sidePicture) return;
  aeonSitesTold_ = true;
  if (build.aeonBuild) {
    for (const FrameUnit& u : frame.units)
      if (u.fractionComplete < 1 && !u.dead) aeonSitesNew_.push_back({{u.position[0], u.position[1], u.position[2]}, u.fractionComplete});
    if (!particles.aeonPoolLeft) particles.aeonPoolLeft = [this](Vec3 at) { return meshes.aeonBuild ? AeonPoolLeft(at) : -1.0f; };
  } else {
    aeonPools_.clear();
  }
}

void World::AddFrame(const Frame& frame, const std::vector<Vec3>& armyColors) {
  TellBuilds(frame);
  auto colorOf = [&](uint32_t army) { return armyColors.empty() ? Vec3{0.6f, 0.6f, 0.6f} : armyColors[army % armyColors.size()]; };
  // [formlook] the places of a held formation from far up: each unit's own symbol, half see-through, over the units' own
  // ([iconrules] as the original: 0x85c6e6, after them)
  if ((!sidePicture || extraView) && !camera.cinematic)
    for (const Ghost& g : ghosts) {
      if (!g.formation || g.unit == 0xffffffffu || OutsidePlayable(g.position.x, g.position.z)) continue;
      const uint32_t army = (g.unit >> 20) & 0xff;
      icons.Add(icons.ForBlueprint(models.UnitBlueprintPath(g.blueprint)), g.position, IconColor(army, colorOf(army)), false, false, false, 0.5f, StrategicIcons::kPlaces);
    }
  TakeDueCombat(static_cast<double>(frame.tick) + frame.blend);  // (hits, impacts, health whose beat is shown now: combat_)
  PushShips(frame);  // [shipmotion]
  // [fogglow] who died and whether the army saw them (its own side's always; another's seen now or at some time)
  if (sight.On() && !extraView) {
    // ([lightcheck] a number living again is another unit's: its death is one to be told)
    for (const FrameUnit& u : frame.units)
      if (!u.dead) {
        if (!deathsTold_.empty()) deathsTold_.erase(u.id);
      } else if (deathsTold_.insert(u.id).second)
        deaths_.push_back({{u.position[0], u.position[1], u.position[2]}, clock_, u.recon == 0xff || u.Seen() || (u.recon & 0x10) != 0});
    // (a clock that went back - a replay run again from an earlier moment: the units that died after it live again, and
    // die again to be told)
    if (std::any_of(deaths_.begin(), deaths_.end(), [&](const KnownDeath& d) { return clock_ < d.when - 1; })) deathsTold_.clear();
    deaths_.erase(std::remove_if(deaths_.begin(), deaths_.end(), [&](const KnownDeath& d) { return clock_ - d.when > 60 || clock_ < d.when - 1; }),
                  deaths_.end());
    if (deathsTold_.size() > 8192) deathsTold_.clear();
  }
  // blasts where the game says an area's damage went off (an area's hits, one a target, merge into one blast), beside
  // the flashes and scorches the effects tell of. A push is no explosion and left out: the trees' own, 'TreeForce', is
  // the same shot's; 'Force' rings knock trees and props over (a commander's warp-in sends several round its start,
  // which made blasts there, and plants that react burnt the start black). Nor is 'TreeFire', which sets trees alight (a
  // Galactic Colossus's claw drops what it held with it, ADFTractorClaw.lua: it made volume explosions there)
  auto push = [](const std::string& type) {
    std::string low = type;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return low.find("force") != std::string::npos || low == "treefire";
  };
  for (const FrameHit& h : combat_.hits)
    if (h.radius > 0 && !h.shield && h.seen && !push(h.damageType))
      blasts.FromImpact({h.position[0], h.position[1], h.position[2]}, h.radius, h.amount, h.tick * 0.1);
  // [rockhits] where shots and beams met something that is not water, the air or a shield (a rock among it, or the ground
  // beside one), as the game says it: a shell's or a beam's direct hit (a blast's area comes with the blasts, below)
  if (rocksNow_ && combat_.impactsKept)
    for (const FrameImpact& m : combat_.impacts)
      if (m.seen && m.kind != FrameImpact::Crash && m.type != "Water" && m.type != "Underwater" && m.type != "Air" && m.type != "Shield")
        RockHit({m.position[0], m.position[1], m.position[2]}, m.kind == FrameImpact::Beam ? 0.15f : 0.25f, {m.direction[0], m.direction[1], m.direction[2]});
  WatchDeaths(frame, armyColors);  // (the debris of what has died: blastDebris)
  if (volumesOn_ && combat_.hitsKept)  // (volume explosions: harm to an area is a blast that large; a push is none)
    for (const FrameHit& h : combat_.hits)
      if (h.radius > 0 && h.seen && !push(h.damageType)) {
        if (VolfxLog* log = VolfxLog::Get()) log->SetArea(h.weapon, h.projectile, h.damageType, h.amount);  // (MOHO64_DEBUG_VOLFX: what harmed it)
        if (AreaMakesVolume(h)) {
          std::string type = h.damageType;  // ('Nuke': a strategic missile's own harm, NukeDamage.lua)
          for (char& c : type) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
          volumes.OfferArea({h.position[0], h.position[1], h.position[2]}, h.radius, static_cast<double>(h.tick) * 0.1, type == "nuke");
        } else if (VolfxLog* log = VolfxLog::Get()) log->Declined(false, h.radius, "high in the air, under the water, a warp-in's or burning on");
      }
  if (freshKindsOf_ != frame.units.data()) ReadFreshKinds(frame);  // [freshkinds] (the models are made below)
  freshKindsOf_ = nullptr;
  CpuTimes::Part("units listed");
  {  // hits on personal shields: each the nearest unit with its shield up that the hit lies at (its
     // place on the model at rest, where the shield's lattice is painted), for the lattice to light there
    std::vector<Effects::MovedOut> hits;
    effects.TakeHits(&hits);
    for (const Effects::MovedOut& moved : hits) {
      // ([stephit] not an effect made on a unit: the footfall dust of a walking unit is made on the unit and moved out
      // to its foot as a shield's hit sparks are moved out to the hit (unit.lua, OnAnimCollision), and each step of a
      // mod's walker with a personal shield lit the shield: Chris's test of 2026-11-13, "its registering his steps as
      // hits causing shield to flicker". A shield's hit effects are made on the shield's own impact entity.)
      if (moved.entity != 0xffffffff &&
          std::any_of(frame.units.begin(), frame.units.end(), [&](const FrameUnit& u) { return u.id == moved.entity; })) {
        if (getenv("MOHO64_DEBUG_SHIELDHITS")) printf("render: shield hits: an effect moved out on unit %u is no hit\n", moved.entity);  // (checks)
        continue;
      }
      const Vec3 hit = moved.at;
      const FrameUnit* best = nullptr;
      float nearest = 1e30f, bestReach = 12;
      for (const FrameUnit& u : frame.units) {
        if (u.dead || !u.Seen() || u.blueprint >= frame.blueprints->size()) continue;
        // (a personal shield: the script has set a shield's mesh on the unit, or the unit's blueprint has
        // a look of its own for one, Display.PersonalShield)
        const bool personal0 = (MeshName(frame, u.mesh) & 2) != 0;  // [meshnames]
        bool personal = personal0;
        const std::string& id = (*frame.blueprints)[u.blueprint];
        if (!personal && u.hasShield && !id.empty()) personal = models.PersonalShield(id).any;
        if (!personal) continue;
        const float d = Length(hit - Vec3{u.position[0], u.position[1], u.position[2]});
        if (d >= nearest) continue;
        // (a big unit is hit far from its middle: within its own size of it, at least 12)
        float reach = 12;
        if (!id.empty()) {
          const Model* m = models.Unit(id);
          if (m && m->ok) reach = std::max(reach, Length(m->boundsMax - m->boundsMin) * 0.5f * m->scale * 1.2f);
        }
        nearest = d, best = &u, bestReach = reach;
      }
      if (!best || nearest > bestReach) continue;  // (a bubble's hit, or one far from any)
      const Quat turn{best->orientation[0], best->orientation[1], best->orientation[2], best->orientation[3]};
      const Vec3 atRest = Rotate(Conjugate(turn), hit - Vec3{best->position[0], best->position[1], best->position[2]});
      if (getenv("MOHO64_DEBUG_SHIELDHITS")) {  // (checks: the hit's place on the unit at rest; and what the simulation's own records say)
        printf("render: shield hits: unit %u hit (the effect made on %u) at rest %.2f %.2f %.2f (the world's %.2f %.2f %.2f, the unit at %.2f %.2f %.2f)\n", best->id,
               moved.entity, atRest.x, atRest.y, atRest.z, hit.x, hit.y, hit.z, best->position[0], best->position[1], best->position[2]);
        for (const FrameHit& h : combat_.hits)
          if (h.shield && h.target == best->id) {
            const Vec3 told = Rotate(Conjugate(turn), Vec3{h.position[0], h.position[1], h.position[2]} - Vec3{best->position[0], best->position[1], best->position[2]});
            printf("render: shield hits:   the simulation's record of beat %u: at rest %.2f %.2f %.2f, its direction %.2f %.2f %.2f, by %s\n", h.tick, told.x, told.y,
                   told.z, h.direction[0], h.direction[1], h.direction[2], h.weapon.c_str());
          }
      }
      std::vector<ShieldHit>& list = shieldHits_[best->id];
      list.push_back({atRest, clock_});
      if (list.size() > 8) list.erase(list.begin());
    }
    for (auto it = shieldHits_.begin(); it != shieldHits_.end();) {
      std::vector<ShieldHit>& list = it->second;
      list.erase(std::remove_if(list.begin(), list.end(), [this](const ShieldHit& h) { return clock_ - h.clock > 1.5 || clock_ < h.clock; }), list.end());
      it = list.empty() ? shieldHits_.erase(it) : std::next(it);
    }
  }
  wear.DropReady();  // [manyunits] (also where nothing of it is on any more)
  if (unitScars || unitSnow || unitDirt || unitGrime || unitDamage) {  // (battle scars and snow on units: what hit whom this beat; unit_wear.h; [unit dirt]; [grime])
    CpuTimes::Part("units' battle scars, snow and dirt watched");  // ([groundfix] the dirt's too)
    // what the simulation says hit a unit or its shield (REQUESTS 36): the marks where and by what; where it says so,
    // health drops with no hit told make none (reclaim, a script's SetHealth)
    wear.exactHits = combat_.hitsKept;
    for (const FrameHit& h : combat_.hits) {
      if ((h.targetKind != 0 && h.targetKind != 1) || !(unitScars || unitSnow || unitGrime || unitDamage)) continue;  // [unit dirt] (the dirt takes no hits)
      UnitWear::HitEvent e;
      e.tick = h.tick;
      e.unit = h.target;
      e.at = {h.position[0], h.position[1], h.position[2]};
      e.way = {h.direction[0], h.direction[1], h.direction[2]};
      e.radius = h.radius;
      e.blueprint = h.projectile;
      e.beam = h.beam;
      e.weapon = h.weapon;
      e.damageType = h.damageType;
      e.amount = h.amount;
      e.shielded = h.shield;
      wear.Tell(e);
    }
    WatchWear(frame);
    CpuTimes::Part("units listed");
  }
  ++frameStamp_;
  if (!warmAtShare) rememberedGone.clear();  // ([settingshold] the minimap's meanwhile: Learn's)
  dyingDrawn = 0;
  bool noFocus = false;
  // [stealthlook] the player's side (own or allied, every army without a focus) and the radar stealth fields it gives off
  auto ourSide = [&](const FrameUnit& u) {
    const uint32_t army = u.Army();
    return focusArmy < 0 || static_cast<int>(army) == focusArmy || (army < 64 && ((alliedArmies >> army) & 1) != 0);
  };
  stealthFields_.clear();
  cloakedNow_ = 0;
  if (stealthLook && look == Look::Modern)
    for (const FrameUnit& u : frame.units)
      if (!u.dead && u.stealthField > 0 && ourSide(u)) stealthFields_.push_back({u.position[0], u.position[2], u.stealthField});
  BeginUnits(frame);  // [unitwork]
  BeginStand();       // [standrows]
  for (const FrameUnit& u : frame.units) {
    if (u.recon == 0xff) noFocus = true;
    if (u.dead) {
      if (u.Seen() && !warmAtShare) remembered_.erase(u.id);  // (the army saw it go; [settingshold] not by a frame made again and again: Learn)
      if (!clearings_.empty()) {  // [underfoot] (a structure dying still stands over what it took until its death is over)
        auto clearing = clearings_.find(u.id);
        if (clearing != clearings_.end()) clearing->second.stamp = frameStamp_, stoodWalk_ = true;
      }
      // A unit that is dying is there until its death is over: a plane falling out of the sky, a ship
      // going down, a walker toppling. Drawn as the simulation moves and poses it, without anything
      // that belongs to a live unit (symbol, bars, lamps, wake; it cannot be pointed at).
      const std::string& dying = (*frame.blueprints)[u.blueprint];
      const Model* body = u.Seen() && !dying.empty() && !OutsidePlayable(u.position[0], u.position[2])
                              ? Known(unitModels_, u.blueprint, frame.blueprints->size(), [&] { return models.Unit(dying); })
                              : nullptr;
      // [debrishull] (a ship whose baked parts were thrown: its hull without them, posed by its sinking as the ship)
      const Model* const whole = body;
      if (body && body->ok)
        if (const Model* hull = debris.HullFor(u.id)) body = hull;
      if (debris.Replaced(u.id)) body = nullptr;  // [debrisairsea] (an aircraft down: its baked pieces are it now)
      if (body && body->ok) {
        Pose pose;
        pose.now = frame.bones.data() + u.firstBone;
        pose.nowCount = u.boneCount;
        pose.next = frame.bones.data() + u.nextFirstBone;
        pose.nextCount = u.nextBoneCount;
        pose.blend = frame.blend;
        Vec3 lies{u.position[0], u.position[1], u.position[2]};
        Quat turned{u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]};
        if (ShipMotion::Pose own; shipMotion && !sidePicture && shipsMotion.Leaving(u.id, (static_cast<double>(frame.tick) + frame.blend) * 0.1, &own)) {  // [shipmotion] (from the pose it was hit in, not level at once)
          // (as RideWaves: how near the surface it lies, and as deep in the sea as it was when it was hit)
          const float off = std::fabs(lies.y - map.water.elevation), near = std::clamp((0.5f - off) / 0.3f, 0.0f, 1.0f);
          lies.y += own.rise * near - HullSink(whole) * own.settled;
          TiltTo(own.slopeX * near, own.slopeZ * near, &turned);
        }
        if (meshes.seraBuild && !IsStructure(u.blueprint, dying)) lies.y -= SeraLift(*whole, pose, u.fractionComplete);  // [serabuild] (shot down on the pad: it dies where it stood)
        meshes.Add(body, Mat4::FromTRS(lies, turned, body->scale), colorOf(u.Army()), u.fractionComplete, &pose, nullptr, nullptr, u.id + 1);
        if (const WearLook* w = WearOf(u.id)) meshes.Wear(*w);  // (its scars go down with it)
        ++dyingDrawn;
        // (ripples: a ship going down, a plane coming down into the water)
        if (!extraView)  // [views] (the ripples are told once a frame, by the first view)
          AskUnit({&u, &dying, body, {u.position[0], u.position[1], u.position[2]}, Quat{u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]}, {}, UnitAsk::Ripples});
      }
      continue;
    }
    // of another army's unit only what the army the picture is for knows: the unit when it is seen,
    // its blip when it is on radar, sonar or omni alone, nothing otherwise
    const std::string& blueprint = (*frame.blueprints)[u.blueprint];
    // (what the army has seen before it remembers: a building stays where it stood, drawn as it
    // was; a unit keeps its own icon when it is a blip)
    // [fogwar] Which are remembered, by the recon bits as the original goes (the engine's reading, 2026-11-03): seen at
    // some time and not now (0x10 without 8); with no radar, sonar or omni bit that can only be a structure (the army's
    // blips of mobile units are deleted when they leave its intel); with one, a mobile unit shows as its blip and a
    // structure as remembered, told by its blueprint's MotionType (no longer by the third letter of its id, "ueb0101":
    // mods' structures named otherwise were not remembered).
    const bool known = u.SeenBefore();
    const bool building = IsStructure(u.blueprint, blueprint);
    const bool remembered = known && u.recon != 0xff && ((u.recon & 7) == 0 || building);
    const bool blip = u.Blip() && !remembered;
    Vec3 position{u.position[0], u.position[1], u.position[2]};
    Quat orientation{u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]};
    const Vec3 color = colorOf(u.Army());
    float fractionComplete = u.fractionComplete;
    // another army's building is kept as it is while it is seen (0x10: seen at some time, which
    // the army's own and its allies' never say), and drawn as it was kept while it is not: what
    // has become of it since, the army does not know
    // [fogwar] a still photo of it (Chris, 2026-11-02: under the fog one sees the structures as last scouted, nothing
    // more): its pose and hidden bones, its treads' scroll, its health and its wear as they were, and nothing that works -
    // no machinery, lamps, dust, outline (below, by asRemembered; its effects by Effects::Hidden, its shield's bubble by
    // the bubble's own sight)
    bool asRemembered = false;
    const Remembered* photo = nullptr;
    if (u.recon != 0xff && (u.recon & 0x10) && (u.Seen() ? building : remembered)) {
      if (u.Seen()) {
        if (!warmAtShare) Remember(frame, u, color);
        else if (auto kept = remembered_.find(u.id); kept != remembered_.end()) kept->second.stamp = frameStamp_;  // (there: not one that is gone)
      } else {
        auto kept = remembered_.find(u.id);
        if (kept != remembered_.end()) {
          kept->second.stamp = frameStamp_;
          position = kept->second.position;
          orientation = kept->second.orientation;
          fractionComplete = kept->second.fractionComplete;
          asRemembered = true;
          photo = &kept->second;
        }
      }
    }
    if (!u.Seen() && !blip && !remembered) continue;
    if (OutsidePlayable(position.x, position.z)) continue;  // (beyond the part of the map that can be played now)
    bool withoutIcon = false;
    if (!blueprint.empty()) {  // its strategic icon, when it is far enough away
      if (u.blueprint >= iconKinds_.size()) iconKinds_.resize(frame.blueprints->size(), nullptr);
      const StrategicIcons::Kind*& kind = iconKinds_[u.blueprint];
      if (!kind) kind = icons.ForBlueprint(models.UnitBlueprintPath(blueprint));
      const bool isSelected = !selected.empty() && selected.count(u.id) != 0;
      // [iconrules]
      withoutIcon = WithoutIcon(u, kind, u.hangsOn < frame.blueprints->size() ? icons.ForBlueprint(models.UnitBlueprintPath((*frame.blueprints)[u.hangsOn])) : nullptr, remembered);
      // [hitblink] (the focus army's own just hit: its symbol is out in some frames)
      const bool blinkedOut = u.hitTick != 0 && focusArmy >= 0 && static_cast<int>(u.Army()) == focusArmy && icons.BlinkedOut(u.hitTick, frame.tick, frame.blend);
      if (!blinkedOut && !withoutIcon)
        icons.Add(kind, position, blip && !known ? unidentifiedColor : IconColor(u.Army(), color), isSelected, blip, known, 1, StrategicIcons::LayerOf(kind, u.layer, isSelected, u.id == hover),
                  u.underlay && !(blip && !known) && u.underlay < frame.blueprints->size() ? icons.UnderlayIcon((*frame.blueprints)[u.underlay]) : -1);
      // [stunmark] (RenderUnitIcon 0x85df89: the game's bolt round the symbol's middle, for every army's unit, at every zoom)
      if (u.stunned && u.Seen() && workBars && !withoutIcon) {  // (seen: of a mere blip the army does not know it)
        if (stunnedMark_ == -2) stunnedMark_ = icons.MarkIcon("stunned");
        icons.AddPlainMark(stunnedMark_, position);
      }
      const Model* bracketed = (isSelected || u.id == hover) && !blip
                                   ? Known(unitModels_, u.blueprint, frame.blueprints->size(), [&] { return models.Unit(blueprint); })
                                   : nullptr;
      if (!selectionMarks) {
        // (none: a cinematic's)
      } else if (isSelected && haveBrackets_) {  // the original's brackets about it, turned as the unit is
        AddBrackets(0, position, orientation, *kind, bracketed, (u.layer & 0x30) != 0, u.id);
      } else if (isSelected) {  // (the game's pictures are not there: a ring)
        const Vec3 forward = Rotate(orientation, {0, 0, 1}), up = Rotate(orientation, {0, 1, 0});
        const bool flying = (u.layer & 0x30) != 0;
        decals.AddMark(selectionRing_, position + Vec3{0, flying ? 0.12f : 0.0f, 0}, kind->selectionX * 2.2f, kind->selectionZ * 2.2f, std::atan2(forward.x, forward.z), true, flying ? &up : nullptr,
                       (uint64_t{u.id} + 1) << 4, position);
      } else if (u.id == hover && hoverKind >= 1 && hoverKind <= 3 && haveBrackets_) {
        AddBrackets(hoverKind, position, orientation, *kind, bracketed, (u.layer & 0x30) != 0, u.id);
      }
    }
    const bool freshModel = u.blueprint >= unitModels_.size() || !unitModels_[u.blueprint].known;  // [groundfix]
    const Model* model = blueprint.empty() || blip
                             ? nullptr
                             : Known(unitModels_, u.blueprint, frame.blueprints->size(), [&] { return models.Unit(blueprint); });
    if (freshModel && debrisWarm_ && model) debris.Warm(model);  // [groundfix] (a kind first drawn: where its paint glows, read ahead)
    // [underfoot] a structure standing or being built (seen, or as last seen): the map's decor under it taken away
    if (building && model) Stand(u.id, model, position, orientation);  // ([lift], [standrows])
    // Its bars, as the original draws them (Chris's pictures of it, 2026-10-13): the life bar under
    // the unit, about as wide as the unit, black with a filling that is green, yellow at middling
    // health and red when low, on every unit near enough to be a model (and, our own rule, on a selected
    // or pointed-at one at any distance); the work bar directly under it, black with an orange filling,
    // on the unit that does the work (of the army the picture is for: the others' work is not the
    // player's to see). And the game's pause mark over a paused unit, above its top.
    // (not on a unit whose script has hidden all of it: what a building is upgraded to stands in
    // the same place, unseen, until it is done, and the original shows no bar for it)
    bool allHidden = false;
    if (photo) {  // [fogwar] (as it was)
      for (const FrameBone& b : photo->bones)
        if (b.bone == 0) {
          allHidden = b.hidden;
          break;
        }
    } else {
      for (uint32_t i = u.firstBone; i < u.firstBone + u.boneCount && i < frame.bones.size(); ++i)
        if (frame.bones[i].bone == 0) {
          allHidden = frame.bones[i].hidden;
          break;
        }
    }
    if (model && model->nothing) allHidden = true;  // [zerosize] (nothing drawn: no bar over it, no box in its place, nothing to point at)
    // [fogwar] (a remembered one: no bars at all - Chris in the original, 2026-11-03: a remembered enemy structure under the
    // fog shows no life bar, only its name and owner on hover; its work and its shield are not the army's to know either)
    const float health = photo ? photo->health : u.health, maxHealth = photo ? photo->maxHealth : u.maxHealth;
    if (!blip && !blueprint.empty() && (u.Seen() || photo) && !allHidden) {
      // (the kind as looked up once for the blueprint above, where it was found)
      const StrategicIcons::Kind* kind = u.blueprint < iconKinds_.size() ? iconKinds_[u.blueprint] : nullptr;
      if (!kind) kind = icons.ForBlueprint(models.UnitBlueprintPath(blueprint));
      const bool own = focusArmy < 0 || static_cast<int>((u.id >> 20) & 0xff) == focusArmy;
      const float away = Length(position - view.eye);
      const bool isSelected = !selected.empty() && selected.count(u.id) != 0;
      const uint32_t army = (u.id >> 20) & 0xff;
      const bool friendly = own || (army < 64 && ((alliedArmies >> army) & 1) != 0);
      // [barsfar] (issue 15: orange bars over the little Cybran builders at any distance.) The work bar asked neither for the
      // distance nor whether the blueprint hides the unit's bars. The original has one list for the health, the shield and the
      // work, and a unit is in it only below 200 of the view's measure (its ui_LifebarRange: 0x85bff0 against 0xf57b74) and
      // where its blueprint hides no bars (0x85c00d, 0x85c08c). The life bar keeps our nearer end, where the symbols come in,
      // and 200 is its end too: FAF's newer builders have an IconFadeInZoom of 2000, so their life bars never ended.
      // (Selected or pointed at, a unit keeps its bars at any distance here; the original has no such exception.)
      constexpr float kBarsTo = 200;
      const bool singled = isSelected || u.id == hover;
      const bool life = lifeBars && !kind->noLifeBar && !photo && maxHealth > 0 && (friendly || lifeBarsOnEnemies) && (singled || icons.Measure(position) < std::min(kind->fadeIn * 0.9f, kBarsTo));  // ([iconzoom] as the icons)
      // (a firing cycle only on the unit under the mouse or selected, unless the player's option says always ([reloadbars],
      // issue 15; off at first): Chris, 2026-10-14, the Summit's
      // reload bar "should only show if I put my cursor over it instead of at all times"; [silobar] not what such a unit builds:
      // a missile submarine's next missile and a carrier's aircraft show as every other unit's work does)
      // ([reloadbars] always: while the cycle runs. The game's own script, unlike FAF's, stops a step short of 1 and leaves
      // it there (mohodata.scd, defaultweapons.lua RenderClockThread): a loaded gun's bar would stand nearly full for good.)
      const auto reloading = [&] {
        auto [it, first] = reloadSeen_.try_emplace(u.id);
        ReloadSeen& seen = it->second;
        // (first asked for, or not for more than 5 beats - the bars were off, the game was set back: what it was then says
        // nothing. Well short of full it is under way: the step left out is a tenth of a second of a cycle of 1 s or more.)
        if (first || frame.tick - seen.looked > 5) seen = {u.workProgress, u.workProgress < 0.85f ? frame.tick : 0, 0};
        if (seen.progress != u.workProgress) seen.progress = u.workProgress, seen.moved = frame.tick;
        seen.looked = frame.tick;
        return seen.moved != 0 && frame.tick - seen.moved <= 5;
      };
      const bool work = workBars && !kind->noLifeBar && own && !photo && u.workProgress > 0 && u.workProgress < 1 && (!kind->fireClock || u.atWork || (reloadBarsAlways && reloading()) || singled) && (singled || icons.Measure(position) < kBarsTo);
      if (life || work) {
        // (the size, height and place the unit's blueprint gives its life bar, in world units: the bar
        // lies that far from the unit's middle down the screen, along the ground)
        const float perPixel = std::max(2 * std::tan(camera.fovY * 0.5f) / static_cast<float>(std::max(screenHeight_, 1)) * away, 1e-5f);
        // (straight down the screen for every unit, wherever in the picture it stands: against the
        // camera's up, along the ground. Toward the eye itself would pull the bars of units at the
        // picture's sides inward, off their units.)
        Vec3 right, up, back;
        camera.Axes(&right, &up, &back);
        Vec3 toEye{-up.x, 0, -up.z};
        const float flat = Length(toEye);
        toEye = flat > 1e-3f ? toEye * (1 / flat) : Vec3{0, 0, 1};
        const Vec3 at = position + toEye * kind->lifeBarOffset;
        // ([thinbars] the original's bars, 0x85cd40: as wide and as high as the blueprint says, in the screen's own pixels,
        // here whole ones and never none; two pixels between one and the next)
        const float wide = std::clamp(kind->lifeBarSize / perPixel, 3.0f, 900.0f);
        const float thick = std::max(std::floor(kind->lifeBarHeight / perPixel + 0.5f), 1.0f);
        // (the life bar, under it the shield's where the unit has one, under that its fuel or its work)
        const bool shield = life && !photo && (u.hasShield || u.shieldRatio > 0);  // (down: an empty bar)
        // [fuelbar] An aircraft's fuel, as the original's (0x85d0b2): under a shield before the work, without one whichever of
        // the two is the further; none left: the bar whole and red for the first half of every second.
        const bool fuel = life && friendly && !photo && u.fuelRatio > -1 && (shield || u.fuelRatio <= 0 || !work || u.fuelRatio > u.workProgress);
        const bool fuelOut = fuel && u.fuelRatio <= 0;
        const size_t before = icons.BarCount();
        float drop = 0;
        auto bar = [&](float share, int what) {
          icons.AddBar(at, share, wide, what, drop, thick);
          drop += std::max(thick + 2, 4.0f);  // (three pixels high at least: icons.cpp)
        };
        if (life) bar(health / maxHealth, 0);
        if (shield) bar(u.shieldRatio, 2);
        if (fuelOut && std::fmod((static_cast<double>(frame.tick) + frame.blend) * 0.1, 1.0) < 0.5) {
          bar(1, 4);
        } else if (fuel && !(fuelOut && work)) {
          bar(u.fuelRatio, 3);
        } else if (work) {
          bar(u.workProgress, 1);
        }
        // (a unit in the life bars' list: where its name would go)
        float ax = 0, ay = 0;
        if (life && icons.BarsAnchor(before, &ax, &ay)) barAnchors.push_back({u.id, ax, ay});
      }
      // ([pausemark] ui request 42, Chris's big test: a switched-off extractor had no mark; the original marks an allied unit
      // that is paused or has a toggle off; [fogwar] none on a remembered photo)
      // ([pausemark2] Chris's test of 2026-11-13, on an ally's paused unit: "make it an option and have it stick closer to
      // the unit vs floating up so high": allies' units only with pauseMarksOnAllies; and the mark centred on the unit's
      // icon place, as the original draws it (its RenderUnitIcon 0x85d9a0 lays the pause picture's quad round the same
      // centre as the icon's, whether the icon is drawn or not: the interface session's reading), not above its top)
      // (a toggle counts only on a finished unit: one still under construction has not had its shield switched on yet,
      // which is no switch a player put off - every shielded unit in a factory's bay carried the mark)
      if (workBars && (own || (friendly && pauseMarksOnAllies)) && !photo && !withoutIcon && (u.paused || (u.ToggledOff() && fractionComplete >= 1))) {
        if (pauseMark_ == -2) pauseMark_ = icons.MarkIcon("pause");
        if (pauseMarkAtIcon) {
          icons.AddMark(pauseMark_, position, 0);
        } else {
          const float top = model && model->ok ? std::max(model->boundsMax.y * model->scale, 0.3f) + 0.35f : kind->selectionZ * 1.1f + 0.4f;
          icons.AddMark(pauseMark_, position + Vec3{0, top, 0}, 16);
        }
      }
    }
    float radius = 0.5f;
    Vec3 centre = position + Vec3{0, 0.4f, 0};
    bool pickBox = false;  // [pick]
    Vec3 pickLo, pickHi;
    if (blip) {
      // (its blip alone, which can be pointed at)
    } else if (PlacedMeshes::Feedback(model)) {
      // [pings] a unit whose mesh is drawn by CommandFeedback4 (the ferry beacons): by that shader's rules after the water
      // (placed.h), unlit, casting no shadow; none of a unit's other looks
      placedDraw.TakeModel(model, Mat4::FromTRS(position, orientation, model->scale));
      centre = position + Rotate(orientation, (model->boundsMin + model->boundsMax) * (0.5f * model->scale));
      radius = Length(model->boundsMax - model->boundsMin) * 0.5f * model->scale;
    } else if (model && model->ok) {
      // (it treads the lying snow where it stands: what is on the ground and seen; a track must not
      // give away a unit the army does not see)
      if (snowLying > 0 && haveMap_ && !u.dead && u.Seen() && position.y - GroundHeight(position.x, position.z) < 1.0f && !deepNow_ && !extraView) {
        const Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
        tracks.Add(u.id, position, std::clamp(std::max(size.x, size.z) * 0.42f, 0.35f, 12.0f));
      }
      // (deep tracks: what drives or walks on the ground presses it, as the army sees it go)
      // [nopress] (the cost map of 2026-12-04: the tracks' share of the unit loop was 4.6 % of the frames' thread, most of
      // a late game's units being structures) a structure lays no track: not asked
      UnitAsk ask{&u, &blueprint, model, position, orientation, {}, 0};  // [unitwork] (asked below, once all it wants is known)
      if (deepNow_ && !building && !u.dead && u.Seen() && fractionComplete >= 1) ask.wants |= UnitAsk::Press;
      // [lift] what floats rides the waves in the picture alone (ocean.h, Ocean::BobAt; World::oceanLift): a ship or a hover
      // unit on the water rises and falls with the long waves under it and pitches and rolls with their slopes; its place in
      // the game, its picking, its icon, its life bar and its wake stay where the game has it
      Vec3 drawAt = position;
      Quat drawTurn = orientation;
      Ocean::Bob rode;  // [hulls]
      float sunk = 0;
      const bool riding = !sidePicture && !building && !u.dead && RideWaves(model, &drawAt, &drawTurn, &rode, &sunk, u.id);  // ([whitecaps] the effects on its bones too)
      Pose pose;
      pose.now = frame.bones.data() + u.firstBone;
      pose.nowCount = u.boneCount;
      pose.next = frame.bones.data() + u.nextFirstBone;
      pose.nextCount = u.nextBoneCount;
      pose.blend = frame.blend;
      {  // (checks: MOHO64_DEBUG_UNITPOSE=<unit id>: its turn and its posed bones as the picture has them, twice a second)
        static const char* which = getenv("MOHO64_DEBUG_UNITPOSE");
        // (2026-11-28: MOHO64_DEBUG_UNITPOSE_OF=<blueprint id> picks the first unit of that kind seen, in place of an id; with
        // either, MOHO64_DEBUG_UNITPOSE_BONES=<how many at most> (12) and MOHO64_DEBUG_UNITPOSE_EVERY=<seconds> (0.5): a
        // factory's whole arm chain over a build, to say how far its arms travel)
        static const uint32_t whichId = which ? static_cast<uint32_t>(strtoul(which, nullptr, 10)) : 0;
        static const char* whichKind = getenv("MOHO64_DEBUG_UNITPOSE_OF");
        static const char* most = getenv("MOHO64_DEBUG_UNITPOSE_BONES");
        static const char* every = getenv("MOHO64_DEBUG_UNITPOSE_EVERY");
        static const size_t mostBones = most ? static_cast<size_t>(strtoul(most, nullptr, 10)) : 12;
        static const double everySeconds = every ? atof(every) : 0.5;
        static uint32_t kindId = 0;  // (the first unit of the kind asked for, once seen)
        static double told = -1;
        if (whichKind && !kindId && blueprint == whichKind) kindId = u.id;
        if (((whichId && u.id == whichId) || (kindId && u.id == kindId)) && clock_ - told >= everySeconds) {
          told = clock_;
          printf("render: unit pose: %u at %.2f s: turn %.3f %.3f %.3f %.3f, %u bones posed now, %u next, blend %.2f\n", u.id, clock_, orientation.x, orientation.y, orientation.z, orientation.w, static_cast<unsigned>(pose.nowCount), static_cast<unsigned>(pose.nextCount), pose.blend);
          for (size_t b = 0; b < pose.nowCount && b < mostBones; ++b)
            printf("render: unit pose:   bone %u (%s): at %.3f %.3f %.3f, turn %.4f %.4f %.4f %.4f%s\n", pose.now[b].bone, pose.now[b].bone < model->bones.size() ? model->bones[pose.now[b].bone].name.c_str() : "?", pose.now[b].position[0], pose.now[b].position[1], pose.now[b].position[2], pose.now[b].orientation[0], pose.now[b].orientation[1], pose.now[b].orientation[2], pose.now[b].orientation[3], pose.now[b].hidden ? " hidden" : "");
        }
      }
      if (photo) {  // [fogwar] (as it stood when last seen: its bones then, not the rest pose)
        pose.now = pose.next = photo->bones.data();
        pose.nowCount = pose.nextCount = static_cast<uint32_t>(photo->bones.size());
        pose.blend = 0;
      }
      if (meshes.seraBuild && !building) drawAt.y -= SeraLift(*model, pose, fractionComplete);  // [serabuild]
      // [machinery] a factory's parts at work (machinery.h): posed after the simulation's bones, as it is seen and finished
      float belt = -1;
      if (model->machinery && !asRemembered && u.Seen() && fractionComplete >= 1)
        belt = machinery.PoseUnit(u, *model, drawAt, drawTurn, UnitFaction(blueprint), &pose);
      // a personal shield: the script has set a shield's mesh on the unit (the name says so; FAF
      // sets other meshes on units too)
      bool shielded = false;
      if (fractionComplete >= 1 && u.Seen()) shielded = (MeshName(frame, u.mesh) & 2) != 0;  // [meshnames]
      // (a shield's last hit, within the second it shows: its age rides on what is built, 3 and a
      // little more, and where it struck on the place a ghost's tint has, which a shielded unit has not)
      // (a mod's own look for its personal shield, Display.PersonalShield: only round its hits, and on a
      // capsule round the unit instead of along its outline)
      const PersonalShieldLook* own = nullptr;
      if ((shielded || u.hasShield) && !blueprint.empty() && !asRemembered) {  // ([fogwar] not on a remembered one)
        const PersonalShieldLook& look = models.PersonalShield(blueprint);
        if (look.any) own = &look;
      }
      auto hits = shieldHits_.find(u.id);
      const ShieldHit* latest = hits == shieldHits_.end() || hits->second.empty() ? nullptr : &hits->second.back();
      const double latestAge = latest ? clock_ - latest->clock : 2;
      // ([shieldhit] personalShieldsAtRest off, the modern look: every shield along its outline only while hit, and what
      // it shows fading with the hit - `built` 5 and a little more, MeshRenderer::Add)
      const bool onlyHits = ShieldOnlyHits(blueprint);
      // [warpin] a commander warping in (warpInColours): a shield's mesh on it and no shield hanging on it (a personal
      // shield that is up has its entity, FrameUnit::hasShield; the UEF's and the Aeon's commanders' shield upgrades set
      // the very mesh their warp-in does), for the six seconds from when the mesh was first seen on it. How far it is
      // rides on what is built, 7 and nine tenths of its share (MeshRenderer::Add); it is no shield: it shows whatever
      // the shields' rest setting says, on a mod's commander too, and nothing of a hit.
      float warpAge = -1;
      if (shielded && !u.hasShield && warpInColours && look == Look::Modern && effectsLook == EffectsLook::Remastered && !asRemembered) {
        auto since = warpSince_.try_emplace(u.id, clock_).first;
        if (clock_ < since->second) since->second = clock_;  // (the clock set back: a replay wound back)
        const double age = clock_ - since->second;
        if (age < kWarpInSeconds) warpAge = static_cast<float>(age / kWarpInSeconds);
        else if (age < kWarpInSeconds + 1) shielded = false;  // (faded out; the script's switch back comes with its beat)
      } else if (!shielded && !warpSince_.empty()) {
        warpSince_.erase(u.id);
      }
      const bool warping = warpAge >= 0;
      if (warping) {
      } else if (own && own->capsule) shielded = false;                            // (the hull shows nothing of it)
      else if (own && own->hitOnly) shielded = latestAge >= 0 && latestAge < 1;  // (along its outline while hit)
      else if (shielded && onlyHits) shielded = latestAge >= 0 && latestAge < 1;
      float built = warping ? 7.0f + 0.9f * warpAge : shielded ? 3.0f : fractionComplete;
      const Vec3* hitAt = nullptr;
      if (shielded && !warping && latestAge >= 0 && latestAge < 1) {
        built = (onlyHits ? 5.001f : 3.001f) + 0.9f * static_cast<float>(latestAge);
        hitAt = &latest->at;
      }
      if (own && own->capsule && own->lattice && hits != shieldHits_.end()) {  // its shell, lit round its hits
        const Model* shell = models.ShieldShell(model, *own);
        shellHits_.clear();
        for (const ShieldHit& h : hits->second) {
          const double age = clock_ - h.clock;
          if (age < 0 || age >= 1) continue;
          const Vec3 on = OnShell(*shell, h.at);  // (where the shot met the game's shield, onto the shell)
          shellHits_.push_back({on.x, on.y, on.z, static_cast<float>(age)});
        }
        if (!shellHits_.empty()) meshes.AddShell(shell, Mat4::FromTRS(drawAt, drawTurn, model->scale), shellHits_);
      }
      // [stealthlook] cloaked: the script set its cloak mesh (FAF's '<mesh>_cloak'): its body a see-through shimmer in its
      // faction's shield colour (the original's ShieldCybran for the UEF and Cybran, ShieldAeon for the Aeon and Seraphim)
      bool cloaked = false;
      if (cloakLook && fractionComplete >= 1 && !asRemembered) cloaked = (MeshName(frame, u.mesh) & 4) != 0;  // [meshnames]
      if (cloaked) {
        ++cloakedNow_;
        const std::string side = UnitFaction(blueprint);
        const Vec3 tint = side == "aeon" || side == "seraphim" ? Vec3{0.75f, 1.0f, 0.7f} : Vec3{0.6f, 0.82f, 1.0f};
        meshes.Add(model, Mat4::FromTRS(drawAt, drawTurn, model->scale), color, 1.25f, &pose, &tint, nullptr, u.id + 1);
        meshes.SeeThroughGhost();
      } else {
      // (and its treads' scroll, where its mesh's treads scroll and its shield's hit does not take the place)
      // ([fogwar] a remembered one with the pose, the treads' scroll and the wear it had when last seen)
      meshes.Add(model, Mat4::FromTRS(drawAt, drawTurn, model->scale), color, built, asRemembered && !photo ? nullptr : &pose, hitAt,
                 model->scrolls && !hitAt ? (photo ? photo->treads : u.treads) : nullptr, u.id + 1);
      meshes.Belt(belt);  // [machinery]
      if (asRemembered && fractionComplete < 1) meshes.StillBuild();  // [fogbuild] (a photo: its build look not at work)
      }
      // [stealthlook] hidden from radar (its stealth on, or within an allied stealth field), the player's side alone: a faint
      // shimmering veil a little out from its body
      const bool veils = stealthLook && look == Look::Modern;  // (the original look draws nothing for radar stealth, as the original)
      bool veiled = veils && !cloaked && !asRemembered && fractionComplete >= 1 && u.Seen() && ourSide(u) && (u.intelOn & 1) != 0;
      if (veils && !veiled && !cloaked && !asRemembered && fractionComplete >= 1 && u.Seen() && ourSide(u))
        for (const StealthField& f : stealthFields_)
          if ((u.position[0] - f.x) * (u.position[0] - f.x) + (u.position[2] - f.z) * (u.position[2] - f.z) < f.radius * f.radius) {
            veiled = true;
            break;
          }
      // (its battle scars and snow: unit_wear.h; [groundfix] its dirt from the first frame it is drawn: its box from the
      // model drawn, which WatchWear, before the models are made, finds only from the next frame)
      if (cloaked) {
        // ([stealthlook] the last model added is its shimmer: no wear on it)
      } else if (photo) {
        Remembered& r = remembered_[u.id];
        if (!r.wearKept) {  // (taken at the first frame it is not seen: one frame on from the last it was)
          const WearLook* w = WearOf(u.id, model);
          r.hasWear = w != nullptr;
          if (w) r.wear = *w;
          r.wearKept = true;
        }
        if (r.hasWear) meshes.Wear(r.wear);
      } else if (const WearLook* w = nullptr; wear.Ready(static_cast<size_t>(&u - frame.units.data()), u.id, clock_, &w) ? w != nullptr : (w = WearOf(u.id, model)) != nullptr) {  // ([manyunits] worked out by WatchWear)
        meshes.Wear(*w);
      }
      // (its outline where it is hidden, hidden_outlines.h: only what the player may see of it now - his own, an ally's,
      // an enemy's in sight - and finished; never a building drawn as it was remembered. Before its veil: MarkLast marks
      // the model added last, and the veil, see-through, writes no outline: a veiled unit had none.)
      if (outlinesNow_ && u.Seen() && !asRemembered && fractionComplete >= 1 && !allHidden)
        MarkOutline(model, drawAt, IconColor(u.Army(), color), building, u.id, u.blueprint < iconKinds_.size() ? iconKinds_[u.blueprint] : nullptr);
      if (veiled) {  // ([stealthlook] its veil, after its wear: Wear takes the model added last)
        // [violetveil] (a Cybran unit's: the original's violet crackle; the others' the pale cyan shimmer)
        const bool violet = violetVeil && UnitFaction(blueprint) == "cybran";
        Vec3 tint = violet ? Vec3{0.46f, 0.30f, 0.95f} : Vec3{0.35f, 0.62f, 0.78f};
        if (violet && !calmVeil && blueprint.size() == 7 && (blueprint[0] | 32) == 'u' && (blueprint[1] | 32) == 'r' && (blueprint[2] | 32) == 'l' && blueprint.compare(3, 4, "0401") == 0) tint = tint * scathisVeil;  // [scathisstealth]
        // ([veilshake] no key of its own: Chris's second test, 2026-11-04, "stealth overlay shakes units and structures up and
        // down very fast". The veil is the unit's own model again, so with the unit's key it took the unit's place in the
        // motion's memory (MeshRenderer::Prepare keeps one place per key, the last model added under it: the veil, 1.035 the
        // size). The frame after, the unit's body was "last seen" 3.5 % larger about its feet, its top 3.5 % of its height
        // higher, and every pixel of it carried that motion: the upscaler's history pulled from above it and the generated
        // frames drew it halfway, a shake up and down at the screen's rate. The veil is see-through and draws no motion of
        // its own (DrawMotion takes the solid models alone), so it needs no key.)
        meshes.Add(model, Mat4::FromTRS(drawAt, drawTurn, model->scale * 1.035f), color, calmVeil ? 1.46875f : !violet ? 1.375f : flowVeil == 1 ? 1.421875f : flowVeil == 2 ? 1.40625f : 1.4375f, &pose, &tint, nullptr, 0);
        meshes.SeeThroughGhost();
      }
      if (model->plasma.radius > 0 && u.fractionComplete >= 1 && !u.dead && u.Seen() && !cloaked) AddPlasma(model, drawAt, drawTurn, pose, u.id);  // [plasma]
      if (u.fractionComplete >= 1 && u.Seen() && !cloaked && lampsOn_ > 0 && !model->lights.empty())  // ([stealthlook] a cloaked one: none)
        AskLamps({model, drawAt, drawTurn, pose, color, u.id, building});                             // ([lift] riding the waves with it)
      // (movement dust: what the army sees moving raises dust, spray or contrails)
      if (dustNow_ && u.Seen() && !asRemembered && fractionComplete >= 1) ask.wants |= UnitAsk::Dust;
      // ([surf] a ship at speed throws spray off its bow)
      // ([hulls] riding the lifted waves: off the sea where it meets the bow)
      if (surfNow_ && u.Seen() && !asRemembered && fractionComplete >= 1) ask.wants |= UnitAsk::Spray;
      // ripples where it floats, hovers or wades in the water (what the army sees)
      if (u.Seen() && !asRemembered && !extraView) ask.wants |= UnitAsk::Ripples;
      if (water.ripples.shipWaves && haveMap_ && !building && !u.dead && u.fractionComplete >= 1 && std::fabs(u.position[1] - map.water.elevation) < 0.02f &&
          u.blueprint < frame.blueprints->size()) {  // [shipwaves]
        const ShipKind& kind = ShipKindOf(u.blueprint, (*frame.blueprints)[u.blueprint]);
        ask.ship = kind.rides && !kind.hover;
      }
      // [floatfoam] (what floats, for the modern water: no foam slab under its floats)
      if (u.Seen() && !asRemembered) ask.wants |= UnitAsk::Afloat;
      // a wake, when it goes on the water: by how far it has come since the frame before
      if (haveMap_ && map.water.present && u.Seen() && std::fabs(position.y - map.water.elevation) < 0.4f) ask.wants |= UnitAsk::Wake;
      // [hulls] a ship sunk a little into the lifted sea: where the waves meet its hull (the water's shader: the white water
      // round it, its hull under the surface hidden by the sea; ocean.h, Ocean::AddHull), its waterline as its box's
      if (riding && sunk > 0 && u.Seen() && fractionComplete >= 1) ask.wants |= UnitAsk::Hull;
      if (riding) ask.rode = rode;
      AskUnit(ask);  // [unitwork]
      centre = position + Rotate(orientation, (model->boundsMin + model->boundsMax) * (0.5f * model->scale));
      radius = Length(model->boundsMax - model->boundsMin) * 0.5f * model->scale;
      // [pick] its selection box (the original's: the top share of the mesh's box its blueprint picks, scaled; a naval factory's
      // model reaches deep under the water and picks its top 0.15)
      const Selection& sel = SelectionOf(u.blueprint, blueprint);
      Vec3 lo = model->boundsMin * model->scale, hi = model->boundsMax * model->scale;
      if (sel.top < 1) lo.y = hi.y - (hi.y - lo.y) * sel.top;
      const float midX = (lo.x + hi.x) * 0.5f, midZ = (lo.z + hi.z) * 0.5f;
      lo.x = midX + (lo.x - midX) * sel.scaleX, hi.x = midX + (hi.x - midX) * sel.scaleX;
      lo.z = midZ + (lo.z - midZ) * sel.scaleZ, hi.z = midZ + (hi.z - midZ) * sel.scaleZ;
      pickBox = true, pickLo = lo, pickHi = hi;
    } else if (model && model->nothing) {
      // [zerosize] (no box either)
    } else {  // not known what it is, or its files cannot be read: a box in the army's colour
      auto byte = [](float v) { return static_cast<uint32_t>(Clamp(v, 0, 1) * 255.0f); };
      draw.Box(centre, {0.4f, 0.4f, 0.4f}, 0xff000000u | byte(color.z) << 16 | byte(color.y) << 8 | byte(color.x));
    }
    if (!allHidden && !(blip && withoutIcon)) {  // ([pick] a blip that shows nothing at all, neither. A unit whose whole mesh its script hid cannot be pointed at)
      Pickable p{u.id, centre, radius};
      p.boxed = pickBox, p.at = position, p.lo = pickLo, p.hi = pickHi, p.turn = orientation;
      pickables_.push_back(p);
    }
  }
  EndUnits();  // [unitwork]
  // remembered buildings that are gone (destroyed where the army did not see it): each stays, as
  // it was last seen, until the army sees the place again and finds it gone
  // (what one army remembers is not another's: a new focus army begins with none)
  if (!warmAtShare) {  // ([settingshold] the frame held may be another army's: Learn has the newest)
    if (noFocus || focusArmy != rememberedFor_) remembered_.clear();
    rememberedFor_ = focusArmy;
  }
  for (auto it = remembered_.begin(); it != remembered_.end();) {
    const Remembered& r = it->second;
    if (r.stamp == frameStamp_) {
      ++it;
      continue;
    }
    const bool seenNow = !warmAll && (!haveMap_ || !sight.On() || sight.SeenAt(r.position.x / static_cast<float>(map.width), r.position.z / static_cast<float>(map.height)));  // [lightcheck] (a warm frame knows no sight yet: nothing is found gone by it)
    if (seenNow || r.blueprint >= frame.blueprints->size()) {
      it = remembered_.erase(it);
      continue;
    }
    const std::string& blueprint = (*frame.blueprints)[r.blueprint];
    if (!blueprint.empty() && !OutsidePlayable(r.position.x, r.position.z)) {
      if (r.blueprint >= iconKinds_.size()) iconKinds_.resize(frame.blueprints->size(), nullptr);
      const StrategicIcons::Kind*& kind = iconKinds_[r.blueprint];
      if (!kind) kind = icons.ForBlueprint(models.UnitBlueprintPath(blueprint));
      const Vec3 iconColor = IconColor((it->first >> 20) & 0xff, r.color);
      if (r.fractionComplete >= 1) {  // [iconrules] (one last seen unfinished has none: WithoutIcon)
        icons.Add(kind, r.position, iconColor, false, false, true);
        if (!warmAtShare) rememberedGone.push_back({kind, r.position, iconColor});
      }
      const Model* model = models.Unit(blueprint);
      if (model && model->ok && !placedDraw.TakeModel(model, Mat4::FromTRS(r.position, r.orientation, model->scale))) {  // [pings]
        // ([fogwar] as it was last seen: its pose and its wear then)
        Pose pose;
        pose.now = pose.next = r.bones.data();
        pose.nowCount = pose.nextCount = static_cast<uint32_t>(r.bones.size());
        pose.blend = 0;
        meshes.Add(model, Mat4::FromTRS(r.position, r.orientation, model->scale), r.color, r.fractionComplete, &pose, nullptr,
                   model->scrolls ? r.treads : nullptr, it->first + 1);
        if (r.wearKept && r.hasWear) meshes.Wear(r.wear);
      }
      if (model && model->ok) ClearUnderStructure(it->first, model, r.position, r.orientation), stoodWalk_ = true;  // [underfoot] (as it was last seen)
    }
    ++it;
  }
  ReleaseClearings();  // [underfoot] (the structures not listed this frame: what they stood over stands again)
  CpuTimes::Part("projectiles, entities, beams listed");
  // ripples: what met the water, as the simulation says it (REQUESTS 36; below, after the shots). A shell's splash
  // is as large as its model, found among this frame's shots (-1: not drawn)
  std::unordered_map<uint32_t, float> waterShots;
  water.ripples.impactsGiven = combat_.impactsKept;
  if (water.ripples.On() && combat_.impactsKept)
    for (const FrameImpact& m : combat_.impacts)
      if (m.seen && m.kind == FrameImpact::Projectile && (m.type == "Water" || m.type == "Underwater")) waterShots.emplace(m.source, -1.0f);
  // [projicons] the shots seen from far up: symbols and small squares over the finished picture. An own or an allied shot
  // always, another army's where the army sees the place now, as the original's.
  if ((!sidePicture || extraView) && !camera.cinematic && icons.ShotsShown(camera, view.width, view.height)) {
    for (const FrameProjectile& p : frame.projectiles) {
      const bool friendly = p.army < 64 && (static_cast<int>(p.army) == focusArmy || ((alliedArmies >> p.army) & 1) != 0);
      if (p.hidden || (!p.seen && !friendly) || OutsidePlayable(p.position[0], p.position[2])) continue;
      if (p.blueprint >= shotIcons_.size()) shotIcons_.resize(frame.blueprints->size(), nullptr);
      const StrategicIcons::ShotKind*& kind = shotIcons_[p.blueprint];
      if (!kind) kind = icons.ShotFor((*frame.blueprints)[p.blueprint]);
      icons.AddShot(kind, {p.position[0], p.position[1], p.position[2]}, IconColor(p.army, colorOf(p.army)), clock_);
    }
  }

  // projectiles: one with a model as that model; the others are effects in the game - where the
  // game's own effect is not on it, a short soft glowing band along the flight stands in
  // (debris, blastDebris: a death's debris shells are the debris's to draw, as torn pieces of what threw them; debris.h)
  const bool debrisShells = blastDebris && look == Look::Modern && haveMap_ && !sidePicture;
  if (debrisShells) debris.BeginShells();
  for (const FrameProjectile& p : frame.projectiles) {
    if (!p.seen) continue;
    const Vec3 position{p.position[0], p.position[1], p.position[2]};
    const std::string& blueprint = (*frame.blueprints)[p.blueprint];
    // (a shot's model is an effect's: the remastered look takes the visuals track's where there is one)
    if (shotsLook_ != effectsLook) {
      shotModels_.clear();
      effects.ForgetShotKinds();  // [shotlight]
      shotsByUnit_.clear();
      shotsLook_ = effectsLook;
    }
    const bool original = effectsLook == EffectsLook::Original || p.original;
    const Model* model = Known(p.original ? originalShotModels_ : shotModels_, p.blueprint, frame.blueprints->size(), [&]() -> const Model* {
      // (an effect entity - the UEF's build cube, a nuke's fireball - may take the visuals track's
      // textures of any path; a weapon's shot under /projectiles/ only its /effects/ ones)
      const bool effect = moho::Vfs::Normalize(blueprint).compare(0, 9, "/effects/") == 0;
      if (!blueprint.empty() && !effect) shotsSeen_.insert(blueprint);  // [unitslive]
      return blueprint.empty() ? nullptr : models.Blueprint(blueprint, original, std::string(), effect);
    });
    // [byunit] the shell of the unit that fired it, where the visuals track made one (the Pillar's larger Gauss shell)
    if (!original && p.launcher && p.launcher < frame.blueprints->size() && !blueprint.empty()) {
      const uint64_t key = (static_cast<uint64_t>(p.blueprint) << 32) | p.launcher;
      auto own = shotsByUnit_.find(key);
      if (own == shotsByUnit_.end()) own = shotsByUnit_.emplace(key, models.ShotByUnit(blueprint, (*frame.blueprints)[p.launcher])).first;
      if (own->second && own->second->ok) model = own->second;
    }
    // (ripples: its splash where it lands in the water, or goes down through it)
    const float shotSize = model && model->ok ? Length(model->boundsMax - model->boundsMin) * 0.5f * model->scale : 0.0f;
    if (!extraView) water.ripples.AddShot(p.id, position, p.stopped, shotSize);  // [views]
    // [rockhits] (a shot that hit something this beat, where the game keeps no impacts: once, the first frame it is seen so)
    if (rocksNow_ && p.stopped && !combat_.impactsKept && !extraView) {
      rockShotsStopped_.push_back(p.id);
      if (std::find(rockShotsBefore_.begin(), rockShotsBefore_.end(), p.id) == rockShotsBefore_.end()) RockHit(position, 0.25f, Length(Vec3{p.velocity[0], p.velocity[1], p.velocity[2]}) > 0.01f ? Normalize(Vec3{p.velocity[0], p.velocity[1], p.velocity[2]}) : Vec3{});
    }
    if (!waterShots.empty())
      if (auto it = waterShots.find(p.id); it != waterShots.end()) it->second = shotSize;
    if (debrisShells && !p.original && model && model->ok &&
        debris.Shell(p.id, p.blueprint, blueprint, position, {p.orientation[0], p.orientation[1], p.orientation[2], p.orientation[3]},
                     {p.velocity[0], p.velocity[1], p.velocity[2]}, p.sized ? p.size[0] : model->scale, p.stopped))
      continue;
    if (model && model->ok) {
      const Quat orientation{p.orientation[0], p.orientation[1], p.orientation[2], p.orientation[3]};
      // in its own colours: the original gives every mesh that is not a unit's opaque white where a
      // unit gets its army's colour (docs/engine-answers.md, render 7)
      // (at the size the simulation holds for it: its blueprint's at launch, grown by its scale
      // velocity, or what a script set: the UEF's box of light round what it builds, a nuke's ball)
      Mat4 at = Mat4::FromTRS(position, orientation, p.sized ? 1.0f : model->scale);
      // [aeonbuild] a pool at a foot (the Colossus' two): wider, or the foot that now stands in it from the start hides it
      float poolWider = 1;
      const float* size = p.size;
      if (build.aeonBuild && !model->lods.empty() && model->lods[0].chrome) {
        float off = 0;
        poolWider = AeonPoolLeft(position, &off);
        AeonPool& pool = aeonPools_.try_emplace(p.id, AeonPool{{p.size[0], p.size[1], p.size[2]}, frameStamp_}).first->second;
        pool.stamp = frameStamp_;
        for (int k = 0; k < 3; ++k) pool.size[k] = std::max(pool.size[k], p.size[k]);
        size = pool.size;
        poolWider = pool.left = std::min(pool.left, poolWider);
        if (off > 0.4f) poolWider *= 1.8f;
        if (poolWider <= 0) continue;
      }
      for (int row = 0; row < 3 && p.sized; ++row)
        for (int k = 0; k < 3; ++k) at.m[row][k] *= std::max(size[k], 0.0f);
      if (tryShot != 1 && !original) {  // [effectspage]
        if (tryShot <= 0) continue;
        for (int row = 0; row < 3; ++row)
          for (int k = 0; k < 3; ++k) at.m[row][k] *= tryShot;
      }
      if (poolWider != 1)  // [aeonbuild]
        for (int row = 0; row < 3; ++row) at.m[row][0] *= poolWider, at.m[row][2] *= poolWider;
      if (placedDraw.TakeModel(model, at)) continue;  // [pings] (one of the CommandFeedback family: placed.h)
      // what fades with its age (the UEF's build slices: whole for two seconds, then gone at
      // 0.145 a second, the original's numbers) says how much of it is left
      float left = 1;
      if (!model->lods.empty() && model->lods[0].fades) left = Clamp(1 - (p.age - 2.0f) * 0.145f, 0, 1);
      // [glitches] (finishedSlabFade) the UEF's build glow slab over a structure no longer under construction: gone within
      // finishedSlabFade seconds of it, not left for the rest of its six-second lifetime
      if (left > 0 && finishedSlabFade > 0 && !model->lods.empty() && model->lods[0].fades && BuildGlowSlab(blueprint)) {
        if (buildingNowStamp_ != frameStamp_) {  // (the frame's units under construction, once a frame and only when asked)
          buildingNowStamp_ = frameStamp_;
          buildingNow_.clear();
          for (const FrameUnit& u : frame.units)
            if (u.fractionComplete < 1) buildingNow_.push_back({{u.position[0], u.position[1], u.position[2]}, 0.0f});
        }
        // (the slab lies centred on its structure, as wide as the structure's mesh and a twentieth more: a unit under
        // construction whose place is within it is the one it is laid over; a slice the build cube left higher up, too)
        const float hx = 0.5f * std::max(p.sized ? p.size[0] : 1.0f, 1.0f) + 0.5f, hz = 0.5f * std::max(p.sized ? p.size[2] : 1.0f, 1.0f) + 0.5f;
        bool under = false;
        for (const auto& b : buildingNow_)
          if (std::fabs(b.first.x - position.x) <= hx && std::fabs(b.first.z - position.z) <= hz) {
            under = true;
            break;
          }
        if (under) {
          leftSlabs_.erase(p.id);
        } else {
          LeftSlab& slab = leftSlabs_.try_emplace(p.id, LeftSlab{clock_, frameStamp_}).first->second;
          slab.stamp = frameStamp_;
          left *= Clamp(1 - static_cast<float>(clock_ - slab.since) / finishedSlabFade, 0, 1);
        }
      }
      // (a nuke's ball of fire is drawn by its age)
      const bool fire = !model->lods.empty() && model->lods[0].nuke;
      if (fire && volumesOn_ && !sidePicture && model->lods[0].nuke == 1) {  // [nukeball] (its volume stands for it)
        const float ball = volumes.BallLeft(position, clock_, p.age);
        if (ball <= 0) continue;
        for (int row = 0; row < 3 && ball < 1; ++row)
          for (int k = 0; k < 3; ++k) at.m[row][k] *= ball;
      }
      // [motes] a mote's drawn size holds two numbers: its whole part how far it is still faded out, in tenths, its
      // fraction how large it is (the "age" it is thinned by: gone at 40)
      if (!model->lods.empty() && model->lods[0].mote) {
        const float told = std::max(p.sized ? p.size[0] : model->scale, 0.0f), faded = std::floor(told);
        if (faded >= 10 || !(told > 0)) continue;
        const float smaller = (told - faded) / told;
        for (int row = 0; row < 3; ++row)
          for (int k = 0; k < 3; ++k) at.m[row][k] *= smaller;
        // (as bright as the game's: its light three times over in the original look, whose picture holds no more than 1 each)
        for (int k = effectsLook == EffectsLook::Original || look == Look::Original ? 3 : 1; k > 0; --k) meshes.Add(model, at, Vec3{faded * 4, 0, 0}, 1);
        continue;
      }
      if (left > 0) meshes.Add(model, at, fire ? Vec3{p.age, 0, 0} : Vec3{1, 1, 1}, left);
      // a remastered missile's engine lights the ground under it (its lights list, as a unit's lamps)
      // ([shotlight] with the shots' lights by their kind it is that light: Effects::LightShots)
      if (left > 0 && !model->lights.empty() && !(effects.shotKinds && effects.shotLight > 0)) AddLamps(model, position, orientation, nullptr, nullptr);
    } else if (!effects.OnEntity(p.id)) {
      const Vec3 velocity{p.velocity[0], p.velocity[1], p.velocity[2]};
      ribbons.PlainBeam(position - velocity * 0.06f, position, {1.0f, 0.95f, 0.78f}, 0.12f);
    }
  }
  if (rocksNow_ && !extraView) {  // [rockhits] (the shots seen stopped this frame, for the next)
    rockShotsBefore_.swap(rockShotsStopped_);
    rockShotsStopped_.clear();
  }
  std::erase_if(aeonPools_, [&](const auto& p) { return frameStamp_ - p.second.stamp > 3; });  // [aeonbuild]
  // [glitches] (finishedSlabFade) the slabs no longer listed forgotten
  for (auto it = leftSlabs_.begin(); it != leftSlabs_.end();) it = it->second.stamp != frameStamp_ ? leftSlabs_.erase(it) : std::next(it);
  {  // ripples from the blasts new this frame over the water (a ship's death, debris falling in); where the simulation's
     // impacts make the shells' splashes (below), shell-sized blasts are theirs already and left out
    std::vector<Blasts::Blast> fresh;
    blasts.TakeNew(&fresh);
    if (rocksNow_)  // [rockhits] (and the rocks the blasts on land reach: scorched, chipped; a scorch laid without heat, a warp-in's, none)
      for (const Blasts::Blast& b : fresh)
        if (!b.splash && !b.water && b.hot) RockHit(b.at, b.size);
    if (water.ripples.On())
      for (const Blasts::Blast& b : fresh) {
        if (b.splash) water.AddRipple(b.at.x, b.at.z, std::clamp(b.size, 0.2f, 0.8f), 0.5f);
        else if (b.water && (!combat_.impactsKept || b.size >= 1.5f))
          water.AddRipple(b.at.x, b.at.z, std::clamp(b.size * 0.5f, 0.4f, 3.0f), std::clamp(b.size * 0.6f, 0.5f, 4.0f));
      }
    // [dents] where the simulation does not say where its shots struck (the effects stand; a host without its impacts),
    // the blasts on the ground dent it, by their scorch (a flash alone: its own size)
    if (deepNow_ && !extraView && !combat_.impactsKept)
      for (const Blasts::Blast& b : fresh)
        if (!b.water && !b.splash) DentGround(b.at, b.scorch > 0 ? b.scorch : b.size);
  }
  // [dents] shell holes where the simulation's shots struck the ground (seen only: a hole must not give away a shot the army
  // did not see), by their weapon's numbers; an aircraft crashing on land by its size and speed. Not where a shot met a unit
  // or anything else, nor a beam's.
  if (deepNow_ && !extraView && combat_.impactsKept)
    for (const FrameImpact& m : combat_.impacts) {
      if (!m.seen || m.type != "Terrain") continue;
      float size = 0;
      if (m.kind == FrameImpact::Projectile) {
        size = ShotDentSize(m.weapon);
      } else if (m.kind == FrameImpact::Crash) {
        const Model* body = m.projectile.empty() ? nullptr : models.Unit(m.projectile);
        const Vec3 half = body && body->ok ? (body->boundsMax - body->boundsMin) * (0.5f * body->scale) : Vec3{1, 1, 1};
        size = std::clamp(std::max(half.x, half.z) * 1.6f, 0.4f, 8.0f) * std::clamp(m.speed / 15, 0.35f, 1.0f);
      }
      if (size > 0) DentGround({m.position[0], m.position[1], m.position[2]}, size);
    }
  // ripples from what met the water (seen only): a shell's splash by its size, a torpedo going off below by its depth
  // (none deeper than 4), a crashing aircraft's by its size and speed, a beam's a little one. (The strengths are
  // judged by eye, not measured against anything of the game's.)
  if (water.ripples.On() && combat_.impactsKept)
    for (const FrameImpact& m : combat_.impacts) {
      const bool surface = m.type == "Water", under = m.type == "Underwater";
      if (!m.seen || (!surface && !under)) continue;
      const float x = m.position[0], z = m.position[2];
      if (m.kind == FrameImpact::Crash) {
        if (!surface) continue;
        const Model* body = m.projectile.empty() ? nullptr : models.Unit(m.projectile);
        const Vec3 half = body && body->ok ? (body->boundsMax - body->boundsMin) * (0.5f * body->scale) : Vec3{1, 1, 1};
        water.AddRipple(x, z, std::clamp(std::max(half.x, half.z), 0.5f, 3.0f), std::clamp(m.speed / 6, 0.5f, 4.0f));
      } else if (m.kind == FrameImpact::Beam) {
        if (surface) water.AddRipple(x, z, 0.4f, 0.3f);
      } else if (surface) {
        const auto shot = waterShots.find(m.source);
        const float size = shot != waterShots.end() && shot->second >= 0 ? shot->second : 0.17f;  // (not drawn: a usual shell's)
        water.AddRipple(x, z, std::clamp(0.4f + 0.6f * size, 0.4f, 1.2f), 1);
      } else {
        const float depth = haveMap_ ? map.water.elevation - m.position[1] : 0;
        if (depth < 4) water.AddRipple(x, z, 0.8f, 0.5f * (1 - std::max(depth, 0.0f) / 4));
      }
    }
  // what scripts made that has a mesh: shields' bubbles and the like, each its mesh blueprint's model
  // (in the effects' look: the remastered one reads the visuals track's textures. A shield's bubble and
  // the flash where it is hit read those of the shield's faction first: the flash's mesh is shared by
  // three factions. The faction is the bubble's, and a flash is made at its bubble's centre.)
  impactBornNext_.clear();
  hitSizesNext_.clear();
  if (energyShields && energy.seraphimHit > 0 && look == Look::Modern) ShieldsHurt(frame);  // [serahit]
  if (entitiesLook_ != effectsLook) {
    entityModels_.clear();
    entityMeshes_.clear();
    entitiesLook_ = effectsLook;
  }
  bubbles_.clear();
  if (effectsLook == EffectsLook::Remastered)
    for (const FrameEntity& f : frame.entities)
      if (f.shield && !f.original && f.mesh < frame.blueprints->size()) {
        const std::string& faction = EntityMeshOf(frame, f.mesh).faction;
        if (!faction.empty()) bubbles_.push_back({{f.position[0], f.position[1], f.position[2]}, faction});
      }
  for (const FrameEntity& f : frame.entities) {
    if (!f.seen || f.mesh >= frame.blueprints->size()) continue;
    const std::string& mesh = (*frame.blueprints)[f.mesh];
    const bool original = effectsLook == EffectsLook::Original || f.original;
    std::string faction;
    EntityMesh* named = nullptr;
    if (!original && !bubbles_.empty()) {
      named = &EntityMeshOf(frame, f.mesh);
      if (f.shield) {
        faction = named->faction;
      } else if (named->section) {
        const Vec3 at{f.position[0], f.position[1], f.position[2]};
        float best = 1.0f;  // (made at its bubble's centre)
        for (const auto& b : bubbles_)
          if (Length(b.first - at) < best) {
            best = Length(b.first - at);
            faction = b.second;
          }
      }
    }
    const Model* model = nullptr;
    if (!faction.empty()) {
      auto made = std::find_if(named->models.begin(), named->models.end(), [&](const auto& m) { return m.first == faction; });
      if (made == named->models.end()) {
        if (!mesh.empty() && vfs_->Exists(moho::Vfs::Normalize(mesh + ".bp"))) model = models.Blueprint(mesh + ".bp", false, faction, true);
        named->models.push_back({faction, model});
      } else {
        model = made->second;
      }
    } else {
      model = Known(original ? originalEntityModels_ : entityModels_, f.mesh, frame.blueprints->size(), [&]() -> const Model* {
        if (mesh.empty() || !vfs_->Exists(moho::Vfs::Normalize(mesh + ".bp"))) return nullptr;  // (a script may write the name in any case)
        return models.Blueprint(mesh + ".bp", original, std::string(), true);
      });
    }
    if (!model || !model->ok) continue;
    Mat4 at = Mat4::FromTRS({f.position[0], f.position[1], f.position[2]}, Quat{f.orientation[0], f.orientation[1], f.orientation[2], f.orientation[3]}, model->scale);
    for (int row = 0; row < 3; ++row)
      for (int k = 0; k < 3; ++k) at.m[row][k] *= f.scale[k];
    // [pings] a mesh of the CommandFeedback family (FAF's pings): drawn by that shader's rules after the water (placed.h)
    if (placedDraw.TakeModel(model, at)) continue;
    // [domecover] a shield's second mesh, which the original draws into the depth alone (never drawn here: ModelLod::hidden)
    if (!model->lods.empty() && model->lods[0].hidden) {
      if (meshes.domesNearestOnly) {
        const Vec3 middle = (model->boundsMin + model->boundsMax) * 0.5f, size = model->boundsMax - model->boundsMin;
        const Vec4 c = at * Vec4{middle.x, middle.y, middle.z, 1};
        const float scale = std::sqrt(at.m[0][0] * at.m[0][0] + at.m[1][0] * at.m[1][0] + at.m[2][0] * at.m[2][0]);
        if (const float radius = std::max(size.x, size.z) * 0.5f * scale; radius > 0) meshes.domeFills.push_back({c.x, c.y, c.z, radius});
      }
      continue;
    }
    // [energy shields] a bubble of energy (energy_shields.h) in place of the plain one; its flashes give it its hits (below)
    const bool energyHere = energyShields && look == Look::Modern && !f.original && !model->lods.empty();
    if (energyHere && model->lods[0].shield) {
      energy.AddBubble(model, at, EntityMeshOf(frame, f.mesh).uefShell);  // [litshell] (the UEF's)
      continue;
    }
    // (in its own colours where its look has no team colour of its own: the original gives every
    // mesh that is not a unit's opaque white; an adjacency's node was a cube in the army's colour)
    const bool teamed = !model->lods.empty() && model->lods[0].teamMask;
    if (!model->lods.empty() && model->lods[0].impact) {
      // a shield's flash where it is hit: drawn by its age (and, the Cybran's, a step sideways that
      // differs from hit to hit, as the original takes it from the time it was made)
      const auto known = impactBorn_.find(f.id);
      const double born = known == impactBorn_.end() ? clock_ : known->second;
      impactBornNext_[f.id] = born;
      const Vec3 aged{static_cast<float>(clock_ - born), static_cast<float>(std::fmod(born, 100.0)) * -0.01f, 0};
      if (energyHere && (energy.aeonDomes || energy.seraphimHit > 0)) aeonFlashes_.push_back({f.id, model, at, aged});  // [aeondomes] [serahit] (laid below, when all bubbles are known)
      else meshes.Add(model, at, aged);
      // [energy shields] a hit: the flash is made at its bubble's centre, its +z toward where it struck (shield.lua)
      if (energyHere)
        energy.AddHit({f.position[0], f.position[1], f.position[2]},
                      Rotate(Quat{f.orientation[0], f.orientation[1], f.orientation[2], f.orientation[3]}, Vec3{0, 0, 1}), static_cast<float>(clock_ - born),
                      energy.seraphimHit > 0 ? HitSize(f, born) : 1.0f);
      continue;
    }
    // (keyed apart from the units: the top bit set)
    meshes.Add(model, at, f.army == 0xff || !teamed ? Vec3{1, 1, 1} : colorOf(f.army), 1, nullptr, nullptr, nullptr, (f.id + 1) | 0x80000000u);
    // [domecover] the Cybran's second layer, right over its first (its technique has two passes): a draw of its own, so that the
    // glow both leave for the original look's bloom adds up as the original's (a colour above 1 says which it is)
    if (meshes.domesNearestOnly && !model->lods.empty() && model->lods[0].shield && model->lods[0].faction == 2) meshes.Add(model, at, Vec3{2, 2, 2});
  }
  if (meshes.domeFills.size() > MeshRenderer::kMostDomeFills) {  // [domecover] (the nearest first: they hide the others)
    const Vec3 eye = Placing().Eye();
    std::partial_sort(meshes.domeFills.begin(), meshes.domeFills.begin() + MeshRenderer::kMostDomeFills, meshes.domeFills.end(),
                      [&](const Vec4& a, const Vec4& b) { return Length(Vec3{a.x, a.y, a.z} - eye) < Length(Vec3{b.x, b.y, b.z} - eye); });
  }
  impactBorn_.swap(impactBornNext_);
  hitSizes_.swap(hitSizesNext_);  // [serahit]
  for (const AeonFlash& f : aeonFlashes_)  // [aeondomes] (an Aeon dome shows a hit by its rings alone, [serahit] a Seraphim one by its veins)
    if (aeonRung_.count(f.id) || energy.OwnHitAt({f.at.m[0][3], f.at.m[1][3], f.at.m[2][3]})) aeonRungNext_.insert(f.id);
    else meshes.Add(f.model, f.at, f.aged);
  aeonRung_.swap(aeonRungNext_), aeonRungNext_.clear();
  aeonFlashes_.clear();
  if (energy.Any())  // [energy shields] how much of each shield is left: its unit's
    for (const FrameUnit& u : frame.units)
      if (u.hasShield && !u.dead) energy.AddOwner({u.position[0], u.position[1], u.position[2]}, u.shieldRatio);
  // a weapon's beam without the game's own effect on it: a plain band in a lightened army colour
  for (const FrameBeam& b : frame.beams) {
    if (effects.OnEntity(b.id) || !b.seen) continue;  // ([fogbeam] not one the army does not see)
    const Vec3 c = colorOf(b.army) * 0.5f + Vec3{0.5f, 0.5f, 0.5f};
    ribbons.PlainBeam({b.start[0], b.start[1], b.start[2]}, {b.end[0], b.end[1], b.end[2]}, c, 0.25f);
  }
  textures.DropFetched();  // (what was read ahead and not used)
  if (wildlife && look == Look::Modern) wildlifeDraw.Listen(frame, combat_);  // (the fighting the birds hear: wildlife.h)
  combat_.clear();         // (handed over above to the looks that answer it: AddCombat)
  CpuTimes::Part(nullptr);
}

// [serahit] What each shield has lost of late (within a third of a second: a shot's flash and what it took reach a frame
// together or a few frames apart).
void World::ShieldsHurt(const Frame& frame) {
  shieldOwners_.clear();
  if (shieldHurt_.size() > 4096) shieldHurt_.clear();
  for (const FrameUnit& u : frame.units) {
    if (!u.hasShield || u.dead) continue;
    ShieldHurt& s = shieldHurt_[u.id];
    if (s.asks < 0) {  // (the Seraphim's shell alone asks how large a hit was; a mod's unit whose side its id does not say may be one)
      const std::string side = frame.blueprints && u.blueprint < frame.blueprints->size() ? UnitFaction((*frame.blueprints)[u.blueprint]) : std::string();
      s.asks = side.empty() || side == "seraphim" ? 1 : 0;
    }
    if (!s.asks) continue;
    shieldOwners_.push_back({{u.position[0], u.position[1], u.position[2]}, u.id});
    if (clock_ - s.at > 0.3) s.lost = 0;
    if (s.last > 0 && u.shieldRatio > 0 && u.shieldRatio < s.last) {  // (0: down or switched off, no shot's doing)
      if (s.lost <= 0) s.at = clock_;
      s.lost += s.last - u.shieldRatio;
    }
    s.last = u.shieldRatio;
    s.before = s.flashes, s.flashes = 0;
  }
}

// [serahit] A flash's size: 1 for a hit that took one in twenty-five of the shield, by the root of it, 0.35 the least; settled
// within the first third of a second, then kept.
float World::HitSize(const FrameEntity& flash, double born) {
  if (shieldOwners_.empty()) return 1;
  const auto known = hitSizes_.find(flash.id);
  float size = known == hitSizes_.end() ? 0.35f : known->second;
  if (clock_ - born < 0.3) {
    ShieldHurt* hurt = nullptr;
    float nearest = std::max(2.0f, flash.scale[0] * 0.075f);
    for (const auto& [at, id] : shieldOwners_) {
      const float d = std::hypot(at.x - flash.position[0], at.z - flash.position[2]);
      if (d < nearest)
        if (const auto it = shieldHurt_.find(id); it != shieldHurt_.end()) nearest = d, hurt = &it->second;
    }
    if (hurt) {
      ++hurt->flashes;
      const float share = hurt->lost / static_cast<float>(std::max({hurt->flashes, hurt->before, 1}));
      size = std::max(size, std::clamp(0.35f + 0.65f * std::sqrt(share / 0.04f), 0.35f, 1.25f));
    }
  }
  return hitSizesNext_[flash.id] = size;
}

void World::PressUnit(const FrameUnit& u, const Frame& frame, const std::string& blueprint, const Model* model, Vec3 position, const Quat& orientation) {
  if (blueprint.empty() || !model || !model->ok) return;
  // (a walker by the bones that stand for its feet, where its pose has them)
  UnitKind& kind = KindKept(u.blueprint, model, frame.blueprints->size());  // [unitkinds]
  if (!kind.path) kind.path = &models.UnitBlueprintPath(blueprint);
  const std::string& path = *kind.path;
  if (!kind.feet) kind.feet = &trackField.FootBones(model, path);  // ([unitwork] looked up ahead: KnowTracks)
  Vec3 feet[8];
  float turns[8] = {};  // [hdprints] (how far each foot is turned from the unit's way, from its rest: its own sole turned with it)
  int footCount = 0;
  for (uint32_t b : *kind.feet) {
    // (at rest, unless the pose moves it; the way from this beat's pose to the next's, as the model is drawn)
    Vec3 now = model->bones[b].position * model->scale, next = now;
    Quat turned = model->bones[b].rotation;
    for (uint32_t i = u.firstBone; i < u.firstBone + u.boneCount && i < frame.bones.size(); ++i)
      if (frame.bones[i].bone == b) {
        now = next = {frame.bones[i].position[0], frame.bones[i].position[1], frame.bones[i].position[2]};
        turned = {frame.bones[i].orientation[0], frame.bones[i].orientation[1], frame.bones[i].orientation[2], frame.bones[i].orientation[3]};
      }
    for (uint32_t i = u.nextFirstBone; i < u.nextFirstBone + u.nextBoneCount && i < frame.bones.size(); ++i)
      if (frame.bones[i].bone == b) next = {frame.bones[i].position[0], frame.bones[i].position[1], frame.bones[i].position[2]};
    const Vec3 way = Rotate(Mul(turned, Conjugate(model->bones[b].rotation)), Vec3{0, 0, 1});
    turns[footCount] = std::fabs(way.x) + std::fabs(way.z) > 1e-3f ? std::atan2(way.x, way.z) : 0.0f;
    feet[footCount++] = position + Rotate(orientation, now + (next - now) * frame.blend);
  }
  trackField.AddUnit(u.id, path, position, orientation, (model->boundsMax - model->boundsMin) * model->scale, feet, footCount, model, turns, &kind.tracks);
}

// [hitches] (readAhead, world.h) Each frame: the next tiers' models and the pads' materials a step on (at most a texture or
// a model each), and the pipelines a game wants later made the first frame their looks are on (each made once: after
// that these are checks alone). As each look draws, so its pipeline is made here: with the same settings.
bool World::LeanSettings() const {
  static const bool never = [] {
    const char* v = std::getenv("MOHO64_LEAN");
    return v && *v == '0';
  }();
  const bool rays = RayShadersOn();
  return !never && look == Look::Modern && inspect == 0 && !softShadows && !bounceLight && !bounceSoft && !(rays && (rayReflections || rayLightShadows)) &&
         !leafLight && !smokeShadows && !volumetricFog && !driftingShadows && !screenLight && !volumetricClouds && !shadowMask && !skyTables;
}

void World::PrepareAhead() {
  // [oceansoft] (2026-12-28: the ocean switched on in a match, or a weather look while it is on: what they need was waited for)
  horizon.unwaited = wakes.unwaited = hullWash.unwaited = water.ocean.bed.unwaited = water.StandsIn();
  decals.tarmacs.readAhead = readAhead;
  models.readAhead = readAhead && haveMap_ && !sidePicture;
  models.shotsAhead = shotsAhead && models.readAhead && aheadRoom_ && effectsLook != EffectsLook::Original;  // [shotahead]
  models.TellPlain();  // [unitslive]
  if (textures.streaming && !sidePicture) {  // [texstream] (textures.h; short of room by the same measure as what is made ahead)
    if (streamRoomFrames_++ % 30 == 0) {
      uint64_t budget = 0, used = 0;
      streamShort_ = device_->MemoryBudget(&budget, &used) && budget > 0 && used + (uint64_t{1} << 30) >= budget / 100 * 85;
    }
    textures.StreamStep(streamShort_);
  }
  if (!sidePicture) models.FineStep(photo);  // [meshstream]
  if (!readAhead || !haveMap_ || sidePicture) return;
  if (aheadRoomFrames_++ % 60 == 0) {  // (room on the card for what is made ahead: aheadRoom_)
    uint64_t budget = 0, used = 0;
    aheadRoom_ = !device_->MemoryBudget(&budget, &used) || budget == 0 || used + (uint64_t{1} << 30) < budget / 100 * 85;
    wreckRoom_ = aheadRoom_ && (budget == 0 || used + (uint64_t{1} << 30) < budget / 100 * 70);  // [wreckahead] (the last room is the living's)
    if (aheadRoom_ != aheadRoomTold_) {  // [aheadroom] (Chris's game of 2026-12-25: every new kind a long frame, and nothing said why)
      aheadRoomTold_ = aheadRoom_;
      printf("render: card: %s: this program uses %.0f MB of the %.0f it may use now (what other programs hold is not in it)\n",
             aheadRoom_ ? "room again, units are made ahead" : "no room to make units ahead: each kind is made when it is first seen",
             static_cast<double>(used) / 1048576.0, static_cast<double>(budget) / 1048576.0);
    }
  }
  models.wrecksAhead = AheadBegun() && wreckRoom_;  // [spikes] [wreckahead]
  textures.MakeAheadStep(1.0);  // [spikes] (what was made ahead off the frames' thread, finished: about a millisecond at most)
  {  // [spikes] (the kinds made ahead: models made while they take less than a millisecond in all, one at least)
    const auto start = std::chrono::steady_clock::now();
    while (models.AheadStep() && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() < 1.0) {
    }
  }
  if (decals.remasteredTarmacs) decals.tarmacs.Ahead();
  device_->BeginBackgroundPipelines();
  decals.PrepareAir();  // [seamarks] (wanted with the first click on an aircraft, in either look)
  device_->EndBackgroundPipelines();
  // [prebuild] the temporal upscaler's (FSR 3) and frame generation's compute pipelines, where they are on (as World::Begin
  // asks for them): a game's load draws its warm frames as photos (World::photo), for which Begin makes neither, so that
  // the game's first frames made them on the frames' thread (Chris's second test, 2026-11-04: 1.53 s and 1.03 s, the
  // driver's first time). Made here on the device's own thread, Begin then finds them made (fsr3State_, framegenState_)
  // and only switches them on; the same Init, so the same pipelines. (Begin's own Init stays for where this has not run:
  // --no-read-ahead, a side picture.) One that the device's thread cannot make draws nothing, as every pipeline asked for
  // in the background; its messages say so.
  if (gSceneSamples == 1 && motionView <= 0 && ((temporalUpscale && fsr3State_ == 0) || (frameGeneration && framegenState_ == 0))) {
    device_->BeginBackgroundPipelines();
    std::string error;
    if (temporalUpscale && fsr3State_ == 0) {
      fsr3State_ = fsr3.Init(&error) ? 1 : -1;
      if (fsr3State_ < 0) fprintf(stderr, "render: FSR 3 cannot be used (%s); FSR 1 stays\n", error.c_str()), fsr3Why_ = error;  // ([cardlog])
    }
    if (frameGeneration && framegenState_ == 0) {
      framegenState_ = framegen.Init(&error) ? 1 : -1;
      if (framegenState_ < 0) fprintf(stderr, "render: FSR 3 frame generation cannot be used (%s)\n", error.c_str()), framegenWhy_ = error;  // ([cardlog])
    }
    device_->EndBackgroundPipelines();
  }
  if (haveMap_ && map.water.present && water.ocean.outside.heights && look == Look::Modern) {  // [edgelive] (the player's "Look" changed in a match)
    device_->BeginLaterPipelines();  // (no loading screen waits for it)
    water.PrepareClassic(true);
    device_->EndLaterPipelines();
  }
  if (look != Look::Modern) return;
  // [session] what the sky and the weather make the first frame they are on (a game's sky comes with its time of day, which
  // the map's warm frames may not have had): the clouds' shaders with a nuke's ring, the weather on the horizon, the light
  // shafts; made on the device's own thread while not wanted yet (each once: after that these return at once)
  {
    device_->BeginBackgroundPipelines();
    if (volumetricClouds && volumeExplosions) clouds.PrepareRings();
    if (volumetricClouds && deepClouds) clouds.PrepareDeep();  // [deepclouds]
    if (water.bedLight && oceanWaves && map.water.present) water.ocean.bed.Prepare();  // [bedlight]
    // ([edgelive] with the machinery round the map too: the player may choose the land outside in the match)
    if (horizonWeather && haveMap_) {
      if (terrain.beyondReach <= 0) device_->BeginLaterPipelines();  // (no loading screen waits for it)
      horizon.PrepareAhead();
      if (terrain.beyondReach <= 0) device_->EndLaterPipelines();
    }
    if (beyondLand && haveMap_ && terrain.beyondReach <= 0 && !sidePicture) {
      device_->BeginLaterPipelines();
      distantLand.PreparePipelines(device_);
      device_->EndLaterPipelines();
    }
    if (lightShafts && volumetricFog) sunlight.PrepareAhead();
    // [zoomhitch] what a zoom out made the first time it reached a height: the clouds laid over the scene (the eye in them)
    // and the dry ground's matt variants (the mud's: its first patch in view)
    if (cloudZoom && volumetricClouds) cloudZoomDraw.PrepareAhead();
    terrain.PrepareMatt();
    device_->EndBackgroundPipelines();
  }
  if (buildNow_) build.PrepareSparks();
  if (groundCover && (ao.strength > 0 || contactShadows)) ao.PrepareCover();
  if (halfOcclusion && (ao.strength > 0 || contactShadows)) ao.PrepareHalf();  // [step2b]
  if (groundCover && grassMade_ && plantsFar) grass.PrepareAhead(plantsReact);  // [plantlod] (the 3D plants' and the far cover's)
  // [prebuild] (Chris's second test, 2026-11-04: "light stuttering early on") what its hitch log had the game's first
  // minutes make the first frame each was wanted: the scene's motion of the ground cover and of what sways (a game's load
  // draws its warm frames as photos, which draw no motion), the ground cover with the blasts' waves, the drives' plumes,
  // the ships' wakes and the wash on their hulls (none of which a load's warm frames have). Each made here the first frame
  // its look is on, on the device's own thread (in a game's load: its warm frames, so the map waits for them as for the
  // rest, WorldPicture::MapReady), by the very code its first use ran, so the picture is the same; after that, checks.
  {
    const bool moving = (motionOn || motionView > 0 || temporalUpscale || frameGeneration) && gSceneSamples == 1;  // (as Begin's `moving`)
    const bool lifted = oceanWaves && oceanLift && map.water.present;  // (the ocean lifting the sea: World::Begin's)
    device_->BeginBackgroundPipelines();
    if (moving && plantMotion && motionView != 4) meshes.PrepareSwayMotion();
    if (groundCover && grassMade_) grass.PrepareVariants(plantsReact, blastWaves, moving && plantMotion && motionView != 4);
    if (exhaustsNow_) exhausts.Prepare();
    if (waterFxMirror && map.water.present) {  // [fxmirror] (the mirrored effects' pipelines: wanted with the first shot over water)
      particles.MirrorReady();
      ribbons.MirrorReady();
      if (volumes.Made()) volumes.MirrorReady();
      if (energyShields) energy.MirrorReady();
    }
    if (map.water.present) wakes.Prepare(lifted);
    if (lifted) hullWash.Prepare();
    if (lifted && horizonWeather && haveMap_) horizon.PrepareRide();  // [oceansoft] (asked for further below while the ocean is off)
    if (lifted) decals.PrepareRide();  // [seamarks] (wanted with the first click on a ship)
    if (ribbons.remastered) ribbons.tracks.Prepare();  // [beamlayers]
    device_->EndBackgroundPipelines();
  }
  if (surf && map.water.present) water.surf.PrepareSpray();
  if (litRain) falling.PrepareLit();
  if (rainSplashes) falling.PrepareSplashes();
  // [snowhitch] the snow's (before the wet ground's: its set read with the snow's) and the wet ground's, their pipelines made on
  // the device's own thread while they are not wanted yet (gfx.h, BeginBackgroundPipelines: a new build's driver takes up to
  // two seconds for each of these, which the first frame would wait for), at once when they are
  if (snowGround && timeOfDay >= 0 && SnowAhead()) {
    const bool now = snow > 0 || snowLying > 0;
    if (!now) device_->BeginBackgroundPipelines();
    PrepareSnow();
    if (!now) device_->EndBackgroundPipelines();
  }
  if (rainGround) {
    const bool now = rain > 0 || wet > 0;
    if (!now) device_->BeginBackgroundPipelines();
    terrain.PrepareWet();
    if (!now) device_->EndBackgroundPipelines();
  }
  // [whitecaps] the ocean's (World::oceanWaves, ocean.h): its compute pipelines and the water's ocean variants for the options
  // on now, made on the device's own thread while it is off, so that switching it on never pauses for the driver (at once,
  // World::Begin, while it is on). Nothing else of it is made while it is off (its fields, its foam: at its first frame).
  if (map.water.present && !oceanWaves) {
    device_->BeginBackgroundPipelines();
    water.ocean.PreparePipelines();
    water.PrepareOcean(waterRipples, winterWater, surf, waterDetail, oceanLift);
    // [oceanhitch] (2026-12-26: switched on in a match the first frame waited 0.45 s for the light on the bed and 0.29 s for the
    // floes on the waves; for later: no loading screen waits for them)
    device_->BeginLaterPipelines();
    if (water.bedLight && look == Look::Modern) water.ocean.bed.Prepare();
    // (whatever oceanLift says now: the game switches it on with the ocean, WorldPicture)
    if (horizonWeather && haveMap_ && look == Look::Modern) horizon.PrepareRide();
    device_->EndLaterPipelines();
    device_->EndBackgroundPipelines();
  }
  // [snowhitch] the low plants under the snow ([undersnow]: the models' nine pipelines with UNDER_SNOW, made the first frame the
  // option is on with a time of day, as World::Render makes them): likewise on the device's own thread while no snow lies
  if (plantsUnderSnow && timeOfDay >= 0) {
    const bool now = snowLying > 0;
    if (!now) device_->BeginBackgroundPipelines();
    meshes.PrepareUnderSnow();
    if (!now) device_->EndBackgroundPipelines();
  }
}

// [plants] Plants that react (plants.h): what stands on the ground near the camera presses them (every model drawn that
// is not scenery, nor a shield's bubble or the like, and stands on the ground: its box from its bounds, turned as it is),
// the game's blasts and its lasting fires burn them; the field and the burnt picture made before the scene's pass, and
// handed to the grass's and the models' shaders (theirs made the first frame it is on).
void World::PreparePlants() {
  plantsNow_ = false;
  meshes.plantsConstants = nullptr;
  grass.plants = nullptr;
  if (!plantsReact || look != Look::Modern || !haveMap_ || sidePicture) return;
  device_->Mark("plants react");
  CpuTimes::Part("plants react");
  if (!meshes.PreparePlants()) return;
  if (groundCover && grassMade_) grass.PreparePlants();
  std::vector<float> boxes;
  // (the field's square: only what stands in it presses. The boxes were once taken in the order the models were added, the
  // first 256 of the whole map, and the field's own cull came after: in a large game the units under the camera were
  // past the 256th, and pressed nothing. No square: the camera too far for anything to be pressed, no boxes at all.)
  float square[4];
  const bool field = plantLife.FieldSquare(camera, square);
  // (a model's box on the ground, from its bounds, turned as it is: `row0..2` the world matrix's top three rows)
  auto press = [&](const Model* model, const float* row0, const float* row1, const float* row2) {
    const Vec3 lo = model->boundsMin, hi = model->boundsMax;
    const float cx = 0.5f * (lo.x + hi.x), cz = 0.5f * (lo.z + hi.z);
    const float x = row0[0] * cx + row0[2] * cz + row0[3], z = row2[0] * cx + row2[2] * cz + row2[3];
    // (its forward and sideways ways on the ground, and its half length and width in the world)
    const Vec3 forward{row0[2], row1[2], row2[2]}, side{row0[0], row1[0], row2[0]};
    const float halfLength = 0.5f * (hi.z - lo.z) * Length(forward) * 0.95f, halfWidth = 0.5f * (hi.x - lo.x) * Length(side) * 0.95f;
    const float r = halfLength + halfWidth;
    if (x + r < square[0] || z + r < square[1] || x - r > square[2] || z - r > square[3]) return;  // (not in the field)
    const float bottom = row1[0] * cx + row1[1] * lo.y + row1[2] * cz + row1[3];
    if (bottom > GroundHeight(x, z) + 1.0f) return;  // (in the air)
    const float flat = std::sqrt(forward.x * forward.x + forward.z * forward.z);
    if (flat < 1e-5f) return;
    boxes.insert(boxes.end(), {x, z, forward.x / flat, forward.z / flat, halfLength, halfWidth, 0, 0});
  };
  if (field) meshes.ForEachAdded([&](const Model* model, const float* row0, const float* row1, const float* row2, const float*, bool scenery) {
    if (scenery || !model || !model->ok || model->lods.empty()) return;
    const ModelLod& l = model->lods[0];
    if (l.glass || l.shield || l.impact || l.frame || l.nuke || l.fades || l.unlit || l.shell) return;  // (light, not a body)
    if (l.border) return;  // [edgetrees] (the machinery the map lies in: round it, its bounds the whole map's)
    press(model, row0, row1, row2);
  });
  // [groundfix] the game's wrecks are scenery (left out above), yet a wreck lies on what grows under it: each unit's wreck
  // in the squares under the field presses it as a unit's box does, for as long as it lies (gone, reclaimed: the plants
  // rise again). Through the props' squares, not every made prop: a game breaks its tree groups up into thousands.
  if (!propCells_.empty() && field) {
    const int cx0 = std::clamp(static_cast<int>((square[0] - propReach_) / kPropCell), 0, propCellsX_ - 1);
    const int cz0 = std::clamp(static_cast<int>((square[1] - propReach_) / kPropCell), 0, propCellsZ_ - 1);
    const int cx1 = std::clamp(static_cast<int>((square[2] + propReach_) / kPropCell), 0, propCellsX_ - 1);
    const int cz1 = std::clamp(static_cast<int>((square[3] + propReach_) / kPropCell), 0, propCellsZ_ - 1);
    for (int cz = cz0; cz <= cz1; ++cz)
      for (int cx = cx0; cx <= cx1; ++cx)
        for (uint32_t id : propCells_[static_cast<size_t>(cz) * static_cast<size_t>(propCellsX_) + static_cast<size_t>(cx)].made) {
          auto made = madeProps_.find(id);
          if (made == madeProps_.end() || !made->second.unitWreck || !made->second.model || !made->second.model->ok) continue;
          const Mat4& m = made->second.world;
          press(made->second.model, m.m[0], m.m[1], m.m[2]);
        }
  }
  // (more in the field than the pass takes, PlantLife::kMostBoxes: the nearest to the field's middle are kept)
  Mark("plants: pressing boxes in the field", boxes.size() / 8, PlantLife::kMostBoxes);
  if (boxes.size() > 8 * static_cast<size_t>(PlantLife::kMostBoxes)) {
    const float mx = 0.5f * (square[0] + square[2]), mz = 0.5f * (square[1] + square[3]);
    std::vector<std::pair<float, uint32_t>> order(boxes.size() / 8);
    for (size_t i = 0; i < order.size(); ++i) {
      const float dx = boxes[i * 8] - mx, dz = boxes[i * 8 + 1] - mz;
      order[i] = {dx * dx + dz * dz, static_cast<uint32_t>(i)};
    }
    std::nth_element(order.begin(), order.begin() + PlantLife::kMostBoxes, order.end());
    std::vector<float> kept(8 * static_cast<size_t>(PlantLife::kMostBoxes));
    for (int i = 0; i < PlantLife::kMostBoxes; ++i) std::copy_n(&boxes[order[i].second * 8], 8, &kept[static_cast<size_t>(i) * 8]);
    boxes.swap(kept);
  }
  plantLife.WatchBlasts(blasts, clock_, decals.groundHeight, [this](Vec3 at, double born) { return effects.WarpInNear(at, born); });  // [latewarp]
  particles.HotEmitters(camera.target, 64, &plantFires_);
  plantLife.WatchFires(plantFires_, clock_, decals.groundHeight);
  plantLife.Prepare(view, camera, boxes, clock_);
  if (!plantLife.Ready()) return;
  plantsNow_ = true;
  meshes.plantsConstants = plantLife.Constants();
  meshes.plantsPress = plantLife.Press();
  meshes.plantsBurnt = plantLife.Burnt();
  grass.plants = &plantLife;
}

void World::PressGround(const Frame& frame) {
  if (!deepNow_ || !frame.blueprints) return;
  for (const FrameUnit& u : frame.units) {
    if (u.dead || !u.Seen() || u.fractionComplete < 1 || u.blueprint >= frame.blueprints->size()) continue;
    const std::string& blueprint = (*frame.blueprints)[u.blueprint];
    PressUnit(u, frame, blueprint, blueprint.empty() ? nullptr : models.Unit(blueprint), {u.position[0], u.position[1], u.position[2]},
              Quat{u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]});
  }
}

void World::DentGround(Vec3 at, float size) {
  if (!deepNow_ || !haveMap_ || !(size >= 0.1f)) return;
  const float ground = map.Height(at.x, at.z);
  if (map.water.present && ground < map.water.elevation - 0.05f) return;  // (under the water: the water's ripples)
  if (std::fabs(at.y - ground) > 0.5f + 0.5f * size) return;              // (in the air: an air burst, a dying aircraft)
  trackField.PressCrater({at.x, ground, at.z}, size);
}

// (as the game sizes the scorch it lays for a shot's impact, Blasts::FromImpact: 0.75 to 0.95 of the weapon's DamageRadius
// across, less below 100 damage; a direct hit's by its damage, at most 0.6. A weapon not known: a middling shell's.)
float World::ShotDentSize(const std::string& weapon) {
  auto found = dentSizes_.find(weapon);
  if (found != dentSizes_.end()) return found->second;
  float size = 0.3f;
  const size_t dash = weapon.find('-');
  if (dash != std::string::npos && dash > 0) {
    const std::string id = weapon.substr(0, dash);
    const int index = std::atoi(weapon.c_str() + dash + 1);  // (1-based, as FAF's weapon ids count)
    const size_t second = weapon.find('-', dash + 1);
    const std::string label = second == std::string::npos ? std::string() : weapon.substr(second + 1);
    BpValue bp;
    auto file = textures.ReadFile(models.UnitBlueprintPath(id));
    if (file && ReadBlueprintFile(*file, &bp)) {
      const std::vector<BpValue>& weapons = bp["Weapon"].items;
      const BpValue* w = index >= 1 && static_cast<size_t>(index) <= weapons.size() ? &weapons[static_cast<size_t>(index) - 1] : nullptr;
      if (!w || (!label.empty() && (*w)["Label"].StringOr(label) != label))  // (by its label, where the count does not match)
        for (const BpValue& v : weapons)
          if (v["Label"].StringOr(std::string()) == label) w = &v;
      if (w) {
        const float radius = static_cast<float>((*w)["DamageRadius"].NumberOr(0)), damage = static_cast<float>((*w)["Damage"].NumberOr(100));
        // ([dents] Chris, 2026-11-08: "too small", sized by the weapon - a big shell's hole much larger than small arms':
        // 1.3 x its radius at full damage, up to 1.4 x for the heaviest; a direct hit's from 0.3 to 1.2 by its damage)
        size = radius > 0 ? 1.3f * radius * std::clamp(0.01f * damage, 0.35f, 1.4f) : std::min(0.3f + damage / 500, 1.2f);
      }
    }
  }
  if (dentSizes_.size() > 4096) dentSizes_.clear();
  dentSizes_[weapon] = size;
  return size;
}

void World::Render() {
  if (!extraView && !sidePicture && particles.frameViews.empty()) rideViews_.assign(1, view);  // [rideseen] (a frame of one view; of several: world_picture.cpp)
  const bool shadowed = haveMap_ && shadowsOn;
  const Camera& placing = Placing();  // (photomode: a photo's tile places as the whole photo; else the camera itself)
  if (beforePasses) beforePasses(*device_);  // [unitpaint]
  if (haveMap_ && terrain.ApplyLooks()) distantLand.PaletteAgain(terrain);  // [layerlooks] (they dispatch: before any pass)
  post.glow = bloom ? 0.5f * std::max(bloomIntensity, 0.0f) / 1.5f : 0.0f;  // (the player's bloom options)
  // (and the original look's own bloom, as the original makes it: the same options, the map's Bloom)
  post.originalBloom.on = bloom && look == Look::Original;
  post.originalBloom.blurScale = std::max(bloomIntensity, 0.0f);
  post.originalBloom.copyAdd = haveMap_ ? map.lighting.bloom : 0.0f;
  // (a stage of the frame: timed on the graphics card and on the processor, for --timings)
  auto Stage = [this](const char* name) {
    device_->Mark(name);
    CpuTimes::Part(name);
  };
  Stage("snow tracks");
  // (the tracks' picture first: its own pass; deep tracks' field in its place while they are on, the kinds of ground
  // made the first time: it dispatches)
  // ([views] a view besides the first draws with the tracks the first one's frame pressed: none pressed again)
  if (deepNow_) {
    if (!extraView) {
      Stage("deep tracks");
      const bool weatherOn = timeOfDay >= 0;
      trackField.Draw(weatherOn ? snow : 0, weatherOn ? rain : 0, terrain.GroundKinds());
    }
  } else if (!extraView) {
    if (!sidePicture) {  // (off: nothing pressed; what lies there fades on, if ever it was on)
      const bool weatherOn = timeOfDay >= 0;
      trackField.Draw(weatherOn ? snow : 0, weatherOn ? rain : 0, trackField.Ready() ? terrain.GroundKinds() : gfx::Texture{});
    }
    if (haveMap_) tracks.Draw(tracksCovering_, snowLying <= 0 || look != Look::Modern || timeOfDay < 0);
  }
  tracksCovering_ = 0;
  CpuTimes::Part("lights and lamp shadows placed");
  FlushLamps();  // [nightlight] (steadyLamps: the frame's lamps lit, once all are in)
  lights.largeFlashAir = 1 - (1 - flashAir) * (timeOfDay >= 0 && look == Look::Modern ? std::clamp(skyLight.daylight, 0.0f, 1.0f) : 1.0f);  // [flashair]
  lights.steady = steadyLamps;
  lampShadowsDrawn = shadowed && lampShadows && look == Look::Modern ? lights.PlaceShadows(placing, view) : 0;
  // the light of flashes and explosions (the remastered look's: particles.h, Flash), fading over its time
  for (Particles::Flash& f : particles.flashes) {
    const float age = static_cast<float>(clock_ - f.born) / std::max(f.seconds, 1e-3f);
    if (age < 0 || age >= 1) continue;
    if (!f.colored) {
      const Vec3 c = lights.RampGlow(f.ramp);
      const float most = std::max({c.x, c.y, c.z, 1e-3f});
      f.color = c * (std::min(most * 3, 1.0f) / most);  // (as bright as its colour is strong, in its own hue)
      f.colored = true;
    }
    const float fade = (1 - age) * (1 - age);
    lights.Add(f.position + Vec3{0, 0.6f, 0}, f.radius, f.color * (1.6f * f.strength * fade * lights.night));
  }
  // lit smoke (particles.h): what burns on and on (a fire on a damaged unit, a burning wreck) is a small light too,
  // flickering, so that the smoke over it glows (the remastered effects' look, as the flashes; not a missile's
  // exhaust, whose shot throws its own)
  litSmokeNow_ = litSmoke && look == Look::Modern && haveMap_;
  particles.litSmoke = litSmokeNow_;
  particles.airLight = litSmokeNow_ && smokeAirLight != 0;  // [smoke air light] (-1: with lit smoke)
  particles.heat = heatShimmer && look == Look::Modern && haveMap_ && !sidePicture;
  if (litSmokeNow_ && particles.remastered && fireLight > 0) {
    particles.HotEmitters(placing.target, 48, &hot_);
    // the fires of one burning thing are one light: a wreck burns in a dozen places a pace apart, and a light for
    // each would add up to a glare (gathered within 3 units; a few together a little brighter than one, at most
    // twice). By day a fire's light is little beside the sun's: a third of it at noon.
    struct Fire {
      Vec3 position, color;
      float size, weight;
      uint32_t id;
      int count;
    };
    std::vector<Fire> fires;
    // (the light a flame throws is deeper than the colour its particles show: a texture's hot core is near white, and
    // their glow taken as the light made the smoke round a fire olive-yellow; mostly a flame's own orange, linear)
    const Vec3 flame{1.0f, 0.36f, 0.08f};
    for (const Particles::Hot& h : hot_) {
      if (h.moving) continue;
      const float most = std::max({h.color.x, h.color.y, h.color.z, 1e-3f});
      const Vec3 color = (h.color * (1 / most) * 0.25f + flame * 0.75f) * std::min(most * 3, 1.0f);
      auto joins = std::find_if(fires.begin(), fires.end(), [&](const Fire& f) { return Length(f.position - h.position) < 3.0f; });
      if (joins == fires.end()) {
        fires.push_back({h.position, color, h.size, h.size, h.id, 1});
        continue;
      }
      const float w = joins->weight + h.size;
      joins->position = (joins->position * joins->weight + h.position * h.size) * (1 / w);
      joins->color = (joins->color * joins->weight + color * h.size) * (1 / w);
      joins->size = std::max(joins->size, h.size);
      joins->weight = w;
      ++joins->count;
    }
    const float daylight = timeOfDay >= 0 && look == Look::Modern ? skyLight.daylight : 1.0f;
    const float byDay = 1 - 0.65f * daylight;
    for (const Fire& f : fires) {
      const float t = static_cast<float>(clock_) * 9.0f + static_cast<float>(f.id % 64) * 1.7f;
      const float flicker = 0.8f + 0.13f * std::sin(t) + 0.07f * std::sin(t * 2.3f + 1.1f);
      const float together = std::min(1 + 0.35f * static_cast<float>(f.count - 1), 2.0f);
      lights.Add(f.position + Vec3{0, std::min(f.size * 0.5f, 1.5f), 0}, std::clamp(f.size * 4.0f, 2.5f, 10.0f),
                 f.color * (fireLight * flicker * together * byDay * lights.night));
    }
  }
  // hot metal (hot_metal.h): the hottest few wrecks' and craters' faint light, the cooling wrecks' thin smoke
  if (hotOn_ && !sidePicture) {
    if (!extraView)  // [views] (a view besides the first: the first's glows, their lights alone; the smoke is the first's)
      decals.ForEachHot(clock_, [&](Vec3 centre, float across, float age, float seconds, uint32_t id) {
        heat.Glowing((uint64_t{2} << 40) | id, centre, across * 0.25f, age, seconds, false);
      });
    if (!extraView && blastDebris)  // [bakeddebris] (a baked death's hot chunks: their light, as a wreck's; no smoke of their own)
      debris.baked.ForEachHot([&](Vec3 centre, float radius, float age, float seconds, uint32_t id) {
        heat.Glowing((uint64_t{3} << 40) | id, centre, radius, age, seconds, false);
      });
    heat.End(&lights, extraView ? nullptr : &particles, placing.target, lights.night);
  }
  // (volume explosions) which are drawn this frame, their light while hot, a nuke's flash and the ground's glow under it;
  // its ring through the clouds
  volumesDrawn_ = false;
  clouds.ringsWanted = volumesOn_;
  clouds.ringStrength = 0;
  if (volumesOn_ && !sidePicture) {
    volumesDrawn_ = volumes.Update(clock_, camera, view) && hide.find("particles") == std::string::npos;
    volumes.AddLights(&lights, lights.night, timeOfDay >= 0 && look == Look::Modern ? skyLight.daylight : 1.0f);
    volumes.CloudRing(clock_, &clouds.ringX, &clouds.ringZ, &clouds.ringRadius, &clouds.ringWidth, &clouds.ringStrength);
  }
  if (buildNow_) build.AddLights(&lights, lights.night);  // (buildfx: the build beams' lights, the sparks thrown)
  if (exhaustsDrawn_) exhausts.AddLights(&lights, lights.night);  // (unitsfx: a light per drive)
  lights.shade = lightShade && look == Look::Modern;  // [lightshade] (the larger lights behind the map's ridges)
  lights.ground = haveMap_ ? &map : nullptr;
  // [hullshade] what stands on the ground this frame, as boxes (units and buildings: not scenery, not what is in the
  // air, not light shown as a model), only while a light large enough for a ground table is there
  lights.hulls = hullShade;
  lights.rayBallMost = hullShade ? 8.0f : 0.0f;
  CpuTimes::Part("lights: what stands in their way");
  lights.StandsNone();
  float large[4];
  if (lights.shade && hullShade && haveMap_ && lights.LargeReach(&large[0], &large[1], &large[2], &large[3])) {
    const float waterAt = map.water.present ? map.water.elevation : -1e30f;
    // ([standswalk] the frame's own list alone: every model of the listed groups is scenery, which stands for no light)
    meshes.ForEachAddedOwn([&](const Model* model, const float* row0, const float* row1, const float* row2, const float* color, bool scenery) {
      if (scenery || !model || !model->ok || model->lods.empty()) return;
      if (row0[3] < large[0] - 24 || row2[3] < large[1] - 24 || row0[3] > large[2] + 24 || row2[3] > large[3] + 24) return;  // (no large light reaches it)
      const ModelLod& l = model->lods[0];
      if (l.glass || l.shield || l.impact || l.frame || l.nuke || l.fades || l.unlit || l.shell) return;  // (light, not a body)
      if (l.border) return;  // [edgetrees]
      const Vec3 lo = model->boundsMin, hi = model->boundsMax;
      const float cx = 0.5f * (lo.x + hi.x), cz = 0.5f * (lo.z + hi.z);
      const Vec3 forward{row0[2], row1[2], row2[2]}, side{row0[0], row1[0], row2[0]};
      const float halfLength = 0.5f * (hi.z - lo.z) * Length(forward), halfWidth = 0.5f * (hi.x - lo.x) * Length(side);
      if (std::min(halfLength, halfWidth) < 0.35f) return;  // (under the finest table's squares)
      const float x = row0[0] * cx + row0[2] * cz + row0[3], z = row2[0] * cx + row2[2] * cz + row2[3];
      const float bottom = row1[0] * cx + row1[1] * lo.y + row1[2] * cz + row1[3];
      // (its top as far as it is built: a structure just begun casts next to nothing)
      const float top = bottom + (row1[1] * (hi.y - lo.y)) * std::clamp(color ? color[3] : 1.0f, 0.0f, 1.0f);
      if (bottom > std::max(GroundHeight(x, z), waterAt) + 1.5f) return;  // (in the air)
      const float flat = std::sqrt(forward.x * forward.x + forward.z * forward.z);
      if (flat < 1e-5f) return;
      lights.Stands(x, z, forward.x / flat, forward.z / flat, halfLength, halfWidth, top);
    });
  }
  // (after everything has said what lights there are; before any pass that has lights reads the view)
  // [beside] with lightsAhead its sums go on beside what follows, down to the ray tracing scene: none of that adds a light,
  // changes the ground or draws with the lights
  const bool ahead = lightsAhead;
  if (ahead) lights.BuildAhead();
  else lights.Build(&view);
  CpuTimes::Part("blasts' waves and dust moved");
  // blasts (blasts.h): the waves and the dust under way near what the camera sees; the debris's chunks moved on and listed
  blastsNow_ = grassBlasts_ = false;
  if (look == Look::Modern && haveMap_ && !sidePicture && (blastWaves || blastDust)) {
    // (what sways, and the grass, are drawn by shaders of their own while waves are under way; they and the blasts' own
    // are made the first frame the options are on, not at the first blast: no stall in the middle of a fight)
    const bool waves = blastWaves && meshes.PrepareBlasts();
    if (waves && groundCover) grass.PrepareBlasts();
    blasts.Prepare(clock_, view, placing.target, waves, blastDust);
    blastsNow_ = blasts.Active() > 0;
    if (blastsNow_ && blastDust) terrain.GroundColours();  // (made the first time here: it dispatches, so not in a pass)
  }
  meshes.blastConstants = blastsNow_ && blasts.Waves() ? blasts.Constants() : nullptr;
  meshes.blastConstantsSize = meshes.blastConstants ? blasts.ConstantsSize() : 0;
  if (dustNow_) {  // movement dust (movement_dust.h): what is over let go of, the rest to the card; the ground's colours
                   // made the first time (it dispatches, so not in a pass)
    CpuTimes::Part("movement dust listed");
    dust.Prepare(view);
    if (dust.DustDrawn() > 0) terrain.GroundColours();
  }
  if (surfNow_) {  // [surf] the spray: the rocks' where waves arrive now, what is over let go of, the rest to the card
    CpuTimes::Part("surf's spray listed");
    water.surf.Prepare(view);
  }
  if ((blastDebris || rocksNow_) && look == Look::Modern && haveMap_ && !sidePicture) {  // ([rockhits] the rocks' chips are the debris's)
    CpuTimes::Part("debris moved");
    debris.rubbleLasts = battleScars ? 0.0f : 120.0f;  // (kept as the scorches are)
    debris.hot = hotOn_;            // (fresh pieces' torn faces glow with hot metal on)
    debris.smoke = &particles;      // (the biggest trail smoke)
    // [whitecaps] (on the lifted waves: where they have the surface, as what floats rides them, Ocean::BobAt)
    if (water.ocean.Riding()) {
      debris.waterRise = [this](float x, float z) {
        Ocean::Bob bob;
        return water.ocean.BobAt(x, z, 0.3f, &bob) ? bob.rise : 0.0f;
      };
    } else {
      debris.waterRise = nullptr;
    }
    debris.Update(clock_, view.eye, &meshes, &blasts);
  }
  {  // the bones of posed models, once for all the frame's passes
    std::vector<const View*> views{&view};
    if (shadowed)
      for (int i = 0; i < shadows.Count(); ++i)
        if (shadows.Draws(i)) views.push_back(&shadows.CascadeView(i));  // ([cardcost] a far cascade kept: not drawn)
    for (int i = 0; i < lampShadowsDrawn; ++i) views.push_back(&lights.ShadowView(i));
    if (bounceSoftNow_ && aboveMap.Draws()) views.push_back(&aboveMap.Looking());  // [softbounce]
    CpuTimes::Part("bones posed");
    meshes.Prepare(views);
  }
  sight.Upload();  // (the fog of war's picture, where a new grid came since the last frame: sight.h)
  if (!extraView) PreparePlants();  // [plants] ([views] the first view's press and burns kept for the others) (plants that react: what presses and burns them; it draws and dispatches, before the scene's pass)
  if ((rayView || (bounceNow_ && !bounceSoftNow_) || reflectNow_ || lightRaysNow_) && RaysReady()) {  // the ray tracing scene, from the models just prepared
    Stage("ray tracing scene");
    rays.refit = rayRefit;  // [cardcost]
    rays.Build(meshes);
    terrain.GroundColours();  // (made the first time here: it dispatches, so not in a pass)
  }
  if (ahead) lights.Build(&view);  // [beside]
  CpuTimes::Part("ground cover placed");  // [waitnames] (not the lights' any more)
  // ground cover: what presses the grass flat (what stands on the ground near the camera: every model drawn that is
  // not scenery, its footprint from its bounds), then where it lies this frame (its shader made the first time)
  grassNow_ = false;
  if (groundCover && look == Look::Modern && !sidePicture && haveMap_) {
    grass.plantsFar = plantsFar;  // [plantlod] (and with it the plants from any distance; before Init: its shaders for them)
    grass.plantsRound = plantsRound;
    grass.plantModels = plantModels;
    if (!grassTried_) {
      grassTried_ = true;
      std::string why;
      grassMade_ = grass.Init(&why);
      if (!grassMade_) fprintf(stderr, "render: ground cover cannot be drawn (%s)\n", why.c_str());
    }
    // (cinecam: a cinematic camera by the eye's height over the ground under it, grass.cpp)
    const Vec3 eye = placing.Eye();
    if (grassMade_ && ((placing.cinematic ? eye.y - GroundHeight(eye.x, eye.z) : placing.distance) <= grass.farthest || grass.plantsFar)) {
      std::vector<float>& discs = coverDiscs_;
      discs.clear();
      // [nightlight] (steadyLamps: all of them first, then the 4,096 nearest what the camera looks at, nearest first, so that
      // the near field's own 256 (GroundCover::Prepare) are the nearest too; before, the first 1,024 in the order the models
      // came in: in a late game some 3,000 stand on the ground, and which of them cleared the plants round them changed as
      // units came and went, plants near groups of units popping in and out, and units past the first 1,024 standing in
      // plants)
      const size_t discsMost = steadyLamps ? std::numeric_limits<size_t>::max() : 3 * 1024;
      meshes.ForEachAdded([&](const Model* model, const float* row0, const float* row1, const float* row2, const float*, bool scenery) {
        if (scenery || !model || discs.size() >= discsMost) return;
        if (!model->lods.empty() && model->lods[0].border) return;  // [edgetrees]
        const float x = row0[3], z = row2[3];
        const float scale = std::sqrt(row0[0] * row0[0] + row1[0] * row1[0] + row2[0] * row2[0]);
        if (row1[3] + model->boundsMin.y * scale > GroundHeight(x, z) + 1.5f) return;  // (in the air)
        const float half = std::max({std::fabs(model->boundsMin.x), std::fabs(model->boundsMax.x), std::fabs(model->boundsMin.z),
                                     std::fabs(model->boundsMax.z)});
        discs.insert(discs.end(), {x, z, half * scale * 0.9f + 0.1f});
      });
      if (debugNight_) nightDiscs_ = std::max(nightDiscs_, static_cast<int>(discs.size() / 3));  // (MOHO64_DEBUG_NIGHTLIGHT)
      if (steadyLamps && discs.size() > 3) {  // [nightlight] (the nearest first; ties by place, not by the order they came in)
        const size_t count = discs.size() / 3, kept = std::min<size_t>(count, 4096);
        std::vector<std::pair<float, uint32_t>>& by = coverBy_;
        by.resize(count);
        for (size_t i = 0; i < count; ++i) {
          const float dx = discs[i * 3] - placing.target.x, dz = discs[i * 3 + 1] - placing.target.z;
          by[i] = {dx * dx + dz * dz, static_cast<uint32_t>(i)};
        }
        // (those kept parted from the rest first, then only they put in order)
        if (kept < count) std::nth_element(by.begin(), by.begin() + static_cast<std::ptrdiff_t>(kept), by.end());
        std::sort(by.begin(), by.begin() + static_cast<std::ptrdiff_t>(kept));
        std::vector<float>& nearest = coverNearest_;
        nearest.clear();
        for (size_t k = 0; k < kept; ++k) nearest.insert(nearest.end(), discs.begin() + by[k].second * 3, discs.begin() + by[k].second * 3 + 3);
        discs.swap(nearest);
      }
      Stage("ground cover pressed flat");
      // (and where the plants grow, made the first time: it dispatches, so before the scene's pass)
      const bool coverMade = plantsReady_ && !coverA_;  // [cover]
      if (plantsReady_ && !coverA_) terrain.CoverDensity(treeMask_, &coverA_, &coverB_);
      // [cover] where nothing grows: the streams, the trails through the meadow (made the first time: it dispatches)
      grass.bare = grass.bareMap.Picture(plantsReady_ ? coverB_ : gfx::Texture{}, terrain.CoverMask(), coverMade);
      grass.tracks = deepNow_ ? trackField.Atlas() : gfx::Texture{};  // (deep tracks: the grass laid flat along them)
      grass.tracksField = deepNow_ ? trackField.Constants() : TrackFieldConstants{};
      grass.Prepare(view, placing, discs);
      grassNow_ = true;
      // [tarmac] none where a remastered pad lies: its coverage over the grass's square (between passes: it draws)
      grass.cleared = {};
      // ([plantlod] with plantsFar, the pads and the waves only where the grass's square is laid out this frame)
      const bool square = !grass.plantsFar || grass.FieldsReady();
      if (decals.remasteredTarmacs && square) {
        decals.TarmacPads(clock_, &padsNear_);
        grass.cleared = decals.tarmacs.ClearCover(view, grass.PadArea(), padsNear_);  // ([foliage] on its own grid)
      }
      if (blastsNow_ && blasts.Waves() && square && grass.PrepareBlasts()) grassBlasts_ = blasts.PrepareField(grass.Area());  // (the blasts' waves over it)
      if (grass.plantsFar) {  // [plantlod] the plants' tiles over the view, what clears them beyond the square, the models' placing
        const float water = map.water.present ? map.water.elevation : -1e9f;
        grass.PrepareFar(view, placing, terrain.HeightTexture(), terrain.HeightUnit(), terrain.GroundColours(), static_cast<float>(map.width),
                         static_cast<float>(map.height), water, plantsReady_ ? coverA_ : gfx::Texture{}, plantsReady_ ? coverB_ : gfx::Texture{});
        bool padsDrawn = false;
        if (decals.remasteredTarmacs && grass.FarField()) {
          if (!square) decals.TarmacPads(clock_, &padsNear_);
          padsDrawn = static_cast<bool>(decals.tarmacs.ClearCover(view, grass.FarArea(), padsNear_, grass.FarField(), GroundCover::kFarField));
        }
        grass.PlaceFar(view, placing, terrain.HeightTexture(), terrain.HeightUnit(), static_cast<float>(map.width), static_cast<float>(map.height), water,
                       padsDrawn);
      }
    }
  }
  // [bouncesky] The rays that meet nothing bring the sky's light, and with the sky from tables that is read from its view: built
  // here, before them, and bound (it was built after them, so they read an empty slot, and the probes lacked the sky's light)
  bool skyTableEarly = false;
  if (bounceNow_ && (bounceSoftNow_ || bounceSky) && view.constants.skyTable[0] > 0.5f && view.constants.skyZenith[3] > 0.5f) {
    Stage("sky's view");
    skyTableEarly = skyDraw.BuildTables(view, skyLight);
    if (!skyTableEarly) view.constants.skyTable[0] = 0;
    device_->SetTexture(kSkyTableSlot, skyTableEarly ? skyDraw.SkyView() : gfx::Texture{});
  }
  if (bounceNow_) {  // bounce light: the probes' rays and their blending
    Stage("bounce light");
    lights.Bind();  // (what the rays meet takes the small lights too)
    if (bounceSoftNow_) {  // [softbounce]
      if (aboveMap.Draws()) {
        aboveMap.Refresh(view);
        device_->BeginPass(aboveMap.Pass());
        meshes.Draw(aboveMap.Looking(), environment_, true);
        aboveMap.Drawn();
        lights.Bind();
      }
      BounceLight::SoftScene s;
      s.above = aboveMap.Map(), s.heights = terrain.HeightTexture();
      s.width = static_cast<float>(map.width), s.height = static_cast<float>(map.height);
      const float numbers[8] = {aboveMap.cornerX, aboveMap.cornerZ, 1 / aboveMap.side, aboveMap.from, aboveMap.depth, ceiling_, terrain.HeightUnit(),
                                map.water.present ? map.water.elevation : -1e4f};
      std::copy(numbers, numbers + 8, s.numbers);
      bounce.Update(view, rays, terrain.NormalMap(), terrain.GroundColours(), sky_, &s);
    } else {
      bounce.Update(view, rays, terrain.NormalMap(), terrain.GroundColours(), sky_);
    }
  }
  if (extraView) water.ocean.PlaceGridFor(camera, view);  // [views] (the first view's sea, its grid for this view)
  if (water.ocean.On() && !extraView) {  // [ocean] ([views] worked out once a frame, by the first view) the wind sea worked out for this frame, its foam moved on (it dispatches: before the scene's pass)
    Stage("ocean");
    water.ocean.Update(camera, view, terrain.HeightTexture(), terrain.HeightUnit());
  }
  if (water.ocean.On()) {  // [bedlight] (for each view: it lies round what its camera looks at)
    if (water.bedLight) Stage("light on the bed");
    water.ocean.LightBed(view, Placing(), water.bedLight);  // (a photo's tiles as the whole photo)
  }
  if (water.ripples.On() && !extraView) {  // ripples on the water ([views] once a frame): their field moved on (it dispatches: before the scene's pass)
    Stage("water ripples");
    water.ripples.Update(camera, view.height, terrain.HeightTexture(), terrain.HeightUnit());
  }
  // wildlife (wildlife.h): the flocks moved on and what is drawn chosen (it dispatches: before the scene's pass)
  wildlifeNow_ = false;
  if (wildlife && look == Look::Modern && haveMap_ && !sidePicture) {
    Stage("wildlife");
    wildlifeNow_ = wildlifeDraw.Update(view, camera, time_, timeOfDay >= 0 ? skyLight.body.y : 1.0f, rain, snowLying, particles.flashes,
                                       terrain.HeightTexture(), terrain.HeightUnit(), terrain.GroundColours());
  } else if (!sidePicture) {
    wildlifeDraw.Pause();
  }
  // (beyondland) the land far off (beyond_land.h): made for the map the first time it is wanted, its colours from the
  // map's ground (that dispatches: before the scene's pass)
  CpuTimes::Part("far land, surround and leaves made ready");  // [waitnames]
  distantLand.Prepare(device_, beyondLand && look == Look::Modern && view.constants.beyond[2] > 0 && !sidePicture, terrain);
  // (surround) the map's sculpted surround: what is drawn made the first time, with the map's colours (that dispatches)
  surround.lean = terrain.lean;  // [lean]
  surround.classic = look != Look::Modern;  // [edgelive]
  surround.Prepare(device_, SurroundShown() && !terrain.beyondCopies && view.constants.beyond[2] > 0, terrain, distantLand);
  // [seasons] leaves in the autumn wind (seasons.h), on a map with an autumn look: which of its broadleaf trees shed this
  // frame (those still standing as they were), and the squares of ground round the camera where its cover grows (the
  // cover's density made the first time, as the ground cover makes it: it dispatches)
  leavesNow_ = false;
  if (fallingLeaves && seasonOpen_ == Season::Autumn && terrain.SeasonOf().listed && look == Look::Modern && haveMap_ && !sidePicture &&
      (leaves.Trees() || plantsReady_)) {
    if (plantsReady_ && !coverA_) terrain.CoverDensity(treeMask_, &coverA_, &coverB_);
    const bool weather = timeOfDay >= 0;
    leavesNow_ = leaves.Prepare(view, camera, weather ? rain : 0.0f, weather ? snow : 0.0f, [this](uint32_t key) {
      if (key >= props_.size()) return false;
      const PlacedProp& p = props_[key];
      if (!p.model || p.model->lods.empty() || p.model->lods[0].sway <= 0) return false;  // (gone, or burnt)
      const float up = std::sqrt(p.world.m[0][1] * p.world.m[0][1] + p.world.m[1][1] * p.world.m[1][1] + p.world.m[2][1] * p.world.m[2][1]);
      return p.world.m[1][1] > 0.85f * up;  // (not felled)
    }, plantsReady_ ? coverA_ : gfx::Texture{});
  }
  CpuTimes::Part("particles and bands moved");
  KeepMapEffects();  // [mapfx]
  particles.Update(clock_, &view);
  ribbons.Update(clock_);

  // [snowbake] the hollows' shade baked over the map where wanted (terrain.h; it dispatches: before the scene's pass)
  if (terrain.snowBake > 0 && snowShade && snowGround && look == Look::Modern && haveMap_ && timeOfDay >= 0 && snowLying > 0)
    terrain.SnowHollow(std::clamp(snowShadeTune[5], 1.0f, 30.0f));
  // [snow ground] the snow's shelter, made the first time snow lies with the option on (it dispatches: before the scene's pass)
  // (the props' raster let go once it is made: made again, should the shelter be)
  if (snowGround && look == Look::Modern && haveMap_ && timeOfDay >= 0 && snowLying > 0 && terrain.SnowShelterWanted()) {
    terrain.SnowShelter(SnowProps());
    if (snowProps_) device_->Destroy(snowProps_);
    snowProps_ = {};
    snowPropsMade_ = false;
  }
  // [decalsnow] the marks' pipelines that lay the same snow (made the first time, before the scene's pass)
  if (snowGround && look == Look::Modern && haveMap_ && timeOfDay >= 0 && snowLying > 0) decals.PrepareSnowGround();
  // [undersnow] the low plants under lying snow (under_snow.h): their shaders made the first frame the option is on with the
  // weather (not when the first snow lies: no stall then), and while snow lies the snow over them as the ground cover has
  // it, for every pass of the models from here on
  meshes.underSnow.depth = 0;
  meshes.underSnow.shelter = {};
  if (plantsUnderSnow && look == Look::Modern && haveMap_ && timeOfDay >= 0 && meshes.PrepareUnderSnow() && snowLying > 0) {
    meshes.underSnow.depth = grass.snowDepth;
    meshes.underSnow.shelter = terrain.SnowShelterPicture();
    meshes.underSnow.materials = terrain.SnowMaterialsLaid();
    meshes.underSnow.groundNormals = terrain.NormalMap();
    meshes.underSnow.mapSize[0] = static_cast<float>(map.width);
    meshes.underSnow.mapSize[1] = static_cast<float>(map.height);
    meshes.underSnow.wind[0] = terrain.snowWind[0];
    meshes.underSnow.wind[1] = terrain.snowWind[1];
    meshes.underSnow.tune[0] = terrain.snowTune[1];
    meshes.underSnow.tune[1] = terrain.snowTune[3];
  }
  {  // [surshadow] (the surround's scenery in the shadow maps, and its ground reading the sun's)
    const bool cast = shadowed && surroundTreeShadows && surround.On() && surround.Detailed() && !surroundCells_.empty();
    meshes.apartShadows = cast;
    surround.castShadows = cast ? 1.0f : 0.0f;
  }
  // the sun's shadow maps first, then the scene into its own picture, then that onto the window
  Stage("sun shadows");
  if (shadowed && shadows.Map()) {  // ([shadowagain] no map: no pass without a target)
    for (int i = 0; i < shadows.Count(); ++i) {
      if (!shadows.Draws(i)) continue;  // [cardcost] (a far cascade kept from a frame before: shadows.h, keepEvery)
      device_->BeginPass(shadows.Pass(i));
      terrain.Draw(shadows.CascadeView(i), true);
      meshes.Draw(shadows.CascadeView(i), environment_, true);
      if (wildlifeNow_) wildlifeDraw.DrawBirds(shadows.CascadeView(i), true);  // (the birds' shadows)
      shadows.Drawn(i);  // [cardcost]
    }
  }
  // the lamps' shadow maps: units and scenery as each lamp sees them
  Stage("lamp shadows");
  for (int i = 0; i < lampShadowsDrawn; ++i) {
    device_->BeginPass(lights.ShadowPass(i));
    meshes.Draw(lights.ShadowView(i), environment_, true);
  }
  if (volumesDrawn_) {  // (volume explosions) each drawn blast's volume at this moment, before the smoke's shadow takes it
    Stage("volume blasts filled");
    volumes.Fill(view);
  }
  // smoke's shadow (smoke.h): the smoke as the sun sees it, for the smoke lit as a volume and (smokeShadows) for what
  // the sun lights under it; before the light in the air and the scene read it
  Stage("smoke's shadow");
  smokeNow_ = false;
  if ((litSmokeNow_ || (smokeShadows && look == Look::Modern && haveMap_)) && !sidePicture && hide.find("particles") == std::string::npos &&
      smokeMap.Place(placing, Vec3{view.constants.sunDirection[0], view.constants.sunDirection[1], view.constants.sunDirection[2]}, &view,
                     smokeShadows && look == Look::Modern)) {
    particles.Gather();
    device_->SetTexture(kSmokeShadowSlot, {});
    device_->BeginPass(smokeMap.Pass());
    particles.DrawSmokeShadow(smokeMap.SunView());
    if (volumesDrawn_) volumes.DrawShadow(smokeMap.SunView());  // (volume explosions)
    device_->SetTexture(kSmokeShadowSlot, smokeMap.Map());
    smokeNow_ = true;
  }
  // the volumetric clouds: where they are and their shadows, before the light in the air and the scene read them
  Stage("clouds' shadows");
  // (cloudzoom) the zoom through them (cloud_zoom.h): whether the layer stays where it is this frame, and how thin
  // (sky) and with it on, the layer lifted by the map's size (CloudZoom::Place)
  float stormNow = 0;
  {  // [stormcells] the storm the clouds show: rain over 0.6 (a rain spell's is 0.5, a storm's 1)
    const float s = std::clamp((rain - 0.6f) / 0.35f, 0.0f, 1.0f);
    stormNow = stormCells ? s * s * (3 - 2 * s) : 0.0f;
  }
  if (deepClouds) clouds.storm = stormNow;  // (known before the zoom asks how thick the layer is; the march of before: below)
  cloudZoomDraw.Place(&clouds, cloudZoom && volumetricClouds && look == Look::Modern && haveMap_, static_cast<float>(map.width), static_cast<float>(map.height));
  clouds.zoom = cloudZoomDraw.For(camera, clouds, cloudZoom && volumetricClouds && look == Look::Modern && haveMap_);
  clouds.storm = stormNow;
  clouds.deep = deepClouds;  // [deepclouds]
  if (sidePicture) clouds.Skip(&view);  // (a frame for something else: the game's frames before kept)
  else clouds.Prepare(&view, camera, volumetricClouds && look == Look::Modern && haveMap_);
  // [sunlight] the drifting cloud shadows' picture (sunlight.h), in the clouds' own shadows' place from here on
  gfx::Texture cloudShadowsNow = clouds.Shadows();
  if (driftingShadows && !sidePicture) Stage("drifting cloud shadows");
  if (!sidePicture && sunlight.Drift(&view, clouds.Shadows())) {
    cloudShadowsNow = sunlight.DriftPicture();
    device_->SetTexture(kCloudShadowSlot, cloudShadowsNow);
  }
  // light in the air: its volume, between the shadow maps and the scene that reads it
  Stage("light in the air");
  air.sunlight = view.constants.shaftBand[0] > 0;  // [sunlight] (the light shafts' band and hazes: sunlight.h)
  air.heights = terrain.HeightTexture();
  air.outside = surround.On() ? surround.Heights() : gfx::Texture{};  // [airland]
  air.outsideUnit = surround.HeightUnit();
  if (air.outside) {
    air.outsideGrid[0] = surround.Origin()[0], air.outsideGrid[1] = surround.Origin()[1];
    air.outsideGrid[2] = 1 / surround.Step(), air.outsideGrid[3] = 1 / static_cast<float>(surround.Samples());
  }
  air.woods = sunlight.Woods();
  air.heightUnit = haveMap_ ? terrain.HeightUnit() : 0.0f;  // (airfix: no air under the ground, air.h)
  air.mapWidth = static_cast<float>(map.width);
  air.mapHeight = static_cast<float>(map.height);
  air.waterLevel = haveMap_ && map.water.present ? map.water.elevation : -1e9f;
  if (sidePicture) air.Skip(&view);
  else air.Build(&view, camera, shadows.Map(), lights.ShadowMap(), &lights, volumetricFog && look == Look::Modern && haveMap_, groundMiddle_);
  if (volumesDrawn_) {  // (volume explosions) the light in each volume, after the shadows it takes, before the scene
    Stage("volume blasts lit");
    device_->SetTexture(kEnvironmentSlot, sky_);
    volumes.Light(view, shadows.Map(), cloudShadowsNow, smokeNow_ ? smokeMap.Map() : gfx::Texture{}, &lights);
  }
  // the sky from tables (when on): its view from the eye this frame, before the sky's pass and the surfaces read it
  bool skyTable = false;
  if (skyTableEarly) {
    skyTable = true;  // [bouncesky]
  } else if (view.constants.skyTable[0] > 0.5f && view.constants.skyZenith[3] > 0.5f) {
    Stage("sky's view");
    skyTable = skyDraw.BuildTables(view, skyLight);
  }
  if (!skyTable) view.constants.skyTable[0] = 0;  // (where it cannot be built: the fitted sky, as without it)
  // [shadowmask] the sun's shadow on the ground worked out once a visible pixel (sun_mask.h): the ground's depth alone (with
  // what lies beyond the map's edge), and the mask from it, which the ground's pass and the contact shadows read
  view.constants.shadowMask[0] = 0;
  terrain.sunMaskRows = {};
  if (shadowMask && shadowed && look == Look::Modern && !sidePicture && sunMask.Size(view.width, view.height)) {
    Stage("sun shadow mask: the ground's depth");
    device_->BeginPass(sunMask.DepthPass());
    terrain.Draw(view, true, true);
    Stage("sun shadow mask");
    device_->SetTexture(kShadowMapSlot, shadows.Map());
    sunMask.groundNormals = terrain.NormalMap();
    sunMask.groundSize[0] = static_cast<float>(map.width);
    sunMask.groundSize[1] = static_cast<float>(map.height);
    sunMask.Compute(&view);
    if (view.constants.shadowMask[0] > 0) terrain.sunMaskRows = sunMask.Rows();  // ([maskwarm] none where it was not made)
  }
  const float clear[4] = {0.05f, 0.06f, 0.08f, look == Look::Modern ? 1.0f : 0.0f};  // [whitelook] (the original look: no glow where nothing is drawn)
  post.BeginScene(view.width, view.height, clear);
  device_->SetTexture(kShadowMapSlot, shadows.Map());
  device_->SetTexture(kLampShadowSlot, lights.ShadowMap());
  device_->SetTexture(kEnvironmentSlot, sky_);
  device_->SetTexture(kAirSlot, air.Volume());
  device_->SetTexture(kCloudShadowSlot, cloudShadowsNow);  // [sunlight] (the clouds' own, or the drifting shadows' with them)
  device_->SetTexture(kSkyTableSlot, skyTable ? skyDraw.SkyView() : gfx::Texture{});
  if (bounceNow_) bounce.Bind();
  if (screenLightNow_) device_->SetTexture(kScreenLightSlot, screenBounce.Picture());  // [screenlight]
  if (glowNow_) glow.Rebind();  // [glowlight]
  if (reflectNow_ || lightRaysNow_) rays.Bind(terrain.NormalMap(), terrain.GroundColours());  // (for the surfaces that trace)
  lights.Bind();
  // [cutpass] (gfx.h: on a card whose long passes are to be cut, what covers the picture is drawn in strips: by its full shader the
  // ground alone held a UHD 630 for longer than its system allows)
  const auto inStrips = [&](int64_t each, const auto& draw) {  // (`each`: pixels a strip)
    const int64_t pixels = static_cast<int64_t>(view.width) * view.height;
    const int strips = meshes.CutsPasses() ? static_cast<int>(std::clamp<int64_t>((pixels + each - 1) / each, 1, 128)) : 1;
    if (strips <= 1) return draw();
    for (int i = 0; i < strips; ++i) {
      device_->CutPass(i, strips);
      draw();
    }
    device_->CutPass();
  };
  const auto each = [&](bool lean) { return lean && terrain.lean && !sidePicture ? 1000000 : 60000; };  // (`lean`: those shaders are really there by now)
  if (haveMap_) {
    Stage("ground");
    if (terrain.lean && !sidePicture && !HeldOff(view.constants)) {  // [lean] (the options said so and the numbers do not)
      fprintf(stderr, "render: the lean ground is not used any more (the water until its full one is made): something they leave out is on\n");
      leanRefused_ = true;
      terrain.lean = surround.lean = decals.lean = false;
      meshes.lean = false;
    }
    inStrips(each(terrain.LeanShown()), [&] { terrain.Draw(view); });
    inStrips(surround.LeanShown() && surround.lean ? 1000000 : 300000, [&] { surround.Draw(view); });  // (surround) the land past the map's edges, where the map brings it (not drawn: nothing)
    Stage("marks on the ground");
    // decals on the ground, before anything stands on it: they read the ground's depth
    // ([decalsnow] the snow the ground has just laid from its shelter, for the marks to lay the same)
    decals.snowGround.shelter = terrain.SnowShelterLaid();
    decals.snowGround.materials = terrain.SnowMaterialsLaid();
    std::copy(terrain.snowWind, terrain.snowWind + 2, decals.snowGround.wind);
    std::copy(terrain.snowTune, terrain.snowTune + 4, decals.snowGround.tune);
    decals.snowGround.mapWidth = static_cast<float>(map.width);
    decals.snowGround.mapHeight = static_cast<float>(map.height);
    // [churn] (the shell holes the ground has just drawn: the game's flat marks give way where one is; with the holes
    // added up, as before, the marks lie over them as before)
    decals.holes.field = deepNow_ && churnedHoles ? trackField.Atlas() : gfx::Texture{};
    decals.holes.kinds = decals.holes.field ? terrain.GroundKinds() : gfx::Texture{};
    decals.holes.constants = deepNow_ ? trackField.Constants() : TrackFieldConstants{};
    if (temporalNow_ && hide.find("decals") == std::string::npos) decals.TrackMarks();  // [markwhole]
    if (decals.Count() && hide.find("decals") == std::string::npos) {
      // [settled] (the settled scars in view laid into their own picture, in passes of its own; Draw lights it once)
      decals.LaySettled(view, camera, post.Depth(), clock_);
      post.BeginColorOnly();
      lights.Bind();
      decals.marksOverCover = grassNow_;  // [markscover]
      decals.Draw(view, camera, post.Depth(), clock_);
      post.ContinueScene();
      lights.Bind();
    }
    if (plantsNow_ && plantLife.AnyBurnt()) {  // [plants] the ground where it burnt, darker (as the marks: it reads the ground's depth)
      Stage("burnt ground");
      post.BeginColorOnly();
      plantLife.DrawGround(view, camera, post.Depth());
      post.ContinueScene();
      lights.Bind();
    }
    // [plantlod] where the ground cover's plants are no longer drawn, their colour on the ground (it reads the ground's depth)
    if (grassNow_ && grass.FarCoverWanted()) {
      Stage("ground cover's far cover");
      post.BeginColorOnly();
      grass.DrawFarCover(view, camera, post.Depth());
      post.ContinueScene();
      lights.Bind();
    }
    // ground cover near the camera (prepared before the pass)
    if (grassNow_) {
      Stage("ground cover");
      // [coverdark] left out of the ambient occlusion (ambient_occlusion.h, CoverBefore): the ground's depth kept before it
      const bool coverOut = look == Look::Modern && (ao.strength > 0 || contactShadows);
      if (coverOut) {
        ao.CoverBefore(view, post.Depth());
        post.ContinueScene();
        lights.Bind();
      }
      // [leftover] under lying snow: with the snow ground, its shelter (deeper in hollows and the lee, thinner under trees)
      grass.snowShelter = terrain.SnowShelterPicture();
      grass.snowMaterials = terrain.SnowMaterialsLaid();  // [plantlod] (the snow's mottled margin)
      grass.snowWind[0] = terrain.snowWind[0];
      grass.snowWind[1] = terrain.snowWind[1];
      std::copy(terrain.snowTune, terrain.snowTune + 4, grass.snowTune);
      grass.Draw(view, camera, terrain.HeightTexture(), terrain.HeightUnit(), terrain.GroundColours(), terrain.NormalMap(),
                 static_cast<float>(map.width), static_cast<float>(map.height), map.water.present ? map.water.elevation : -1e9f,
                 plantsReady_ ? coverA_ : gfx::Texture{}, plantsReady_ ? coverB_ : gfx::Texture{}, grassBlasts_ ? blasts.Field() : gfx::Texture{});
      if (coverOut) {  // [coverdark] (and where it lies)
        ao.CoverAfter(view, post.Depth());
        post.ContinueScene();
        lights.Bind();
      }
    }
    // [markscover] (Chris's big test of 2026-12-29: selected units' brackets jittered in front of and behind them while zooming:
    // in undergrowth they showed only in bits between the leaves, other bits with every picture)
    if (decals.AnyOverCover()) {
      Stage("units' marks over the ground cover");
      post.BeginColorOnly();
      decals.DrawOverCover(view, camera, post.Depth(), clock_);
      post.ContinueScene();
      lights.Bind();
    }
    // range rings on the land, before anything stands on it (their picture is made from the
    // ground's depth; over the water they are laid after the water)
    Stage("units and scenery");
    // (movement dust, movement_dust.h: over the scenery and under the units, which are drawn over it: it never hides them)
    const bool dustUnder = dustNow_ && dust.Under();
    auto drawDustUnder = [&] {
      Stage("movement dust: under the units");
      lights.Bind();
      dust.DrawUnder(view, post.Depth(), camera.zNear, terrain.HeightTexture(), terrain.HeightUnit(), terrain.GroundColours(), static_cast<float>(map.width),
                     static_cast<float>(map.height), litSmokeNow_);
      Stage("units, over the movement dust");
    };
    if (ranges.Any()) {
      ranges.waterLevel = map.water.present ? map.water.elevation : -1e9f;
      ranges.night = lights.night;
      ranges.Build(view, camera, post.Depth());
      // (the trees and rocks first, the lines over them, then the units over the lines: in the
      // original a ring shows across a wood and is hidden where a unit stands)
      post.ContinueScene();
      lights.Bind();
      meshes.Draw(view, environment_, false, false, 1);
      post.BeginColorOnly();
      ranges.Lay(view, camera, post.Depth(), false);
      if (dustUnder) drawDustUnder();
      post.ContinueScene();
      lights.Bind();
      meshes.Draw(view, environment_, false, false, 2);
    } else if (dustUnder) {  // (movement dust: the scenery, the dust over it, the units over the dust)
      meshes.Draw(view, environment_, false, false, 1);
      post.BeginColorOnly();
      drawDustUnder();
      post.ContinueScene();
      lights.Bind();
      meshes.Draw(view, environment_, false, false, 2);
    } else if (hide.find("models") == std::string::npos) {  // (--hide models: to measure)
      meshes.Draw(view, environment_);
    }
    draw.Flush(view);
    if (wildlifeNow_) {  // the birds, with what is solid
      Stage("wildlife: birds");
      wildlifeDraw.DrawBirds(view);
    }
    if (horizonNow_) {  // [horizon] the icebergs far out, with what is solid (before the water, which foams round them)
      Stage("horizon: icebergs");
      horizon.DrawSolid(view);
    }
    // [shadowmask] (the ground's pass has read the mask; of what comes after only the contact shadows do, where they see the
    // ground: AmbientOcclusion::sunMask)
    view.constants.shadowMask[0] = 0;
    ao.sunMask = terrain.sunMaskRows;
    ao.maskAhead = shadowMask && shadowed && look == Look::Modern && !sidePicture && !device_->IndirectDraws() && device_->IndirectDrawsLater();  // [maskwarm]
    ao.sunMaskDepth = terrain.sunMaskRows ? sunMask.Depth() : gfx::Texture{};
    ao.sunMaskWords = sunMask.Words();
    ao.sunMaskHeight = sunMask.Height();
    terrain.sunMaskRows = {};
    // ambient occlusion: from the depth of everything solid, laid over it before the water
    Stage("ambient occlusion");
    // ((dusk turn) they darken toward the falling light whatever its colour: none at the moment it changes sides)
    ao.contactShadows = contactShadows ? 0.8f * (timeOfDay >= 0 && look == Look::Modern ? skyLight.fallIn : 1.0f) : 0.0f;
    ao.pixelScale = photoPixel;  // (photofix2: a photo's frame reaches as far as the window's)
    ao.half = halfOcclusion;     // [step2b]
    if (look == Look::Modern && (ao.strength > 0 || ao.contactShadows > 0)) {
      ao.Compute(view, camera, post.Depth());
      post.ContinueScene();
      ao.Apply(view);
    }
    if (screenLightNow_ && post.CopyBehind()) {  // [screenlight] gathered from everything solid, for the next frame's surfaces
      Stage("bounce light from the screen");
      screenBounce.Build(view, camera, post.Behind(), post.Depth());
      post.ContinueScene();
      lights.Bind();
    }
    if (distantLand.On()) {  // (beyondland) the land far off: after the map's own (no occlusion out there), before the clouds and the sky
      Stage("land far off");
      lights.Bind();
      distantLand.Draw(view);
    }
    if (leavesNow_) {  // [seasons] the falling leaves, with what is solid (after the ambient occlusion: no halo round them)
      Stage("falling leaves");
      lights.Bind();
      leaves.Draw(view, terrain.HeightTexture(), terrain.HeightUnit());
    }
    // the clouds as volumes (when on): from the depth of everything solid, before the sky lays them over itself
    if (clouds.Shadows()) {
      Stage("clouds");
      clouds.Build(view, camera, skyLight, post.Depth());
      post.ContinueScene();
      lights.Bind();
    }
    Stage("sky");
    skyDraw.starry = starryNight ? 1.0f : 0.0f;  // [starry]
    skyDraw.cloudsBelowLater = clouds.Zoomed() && clouds.DeepNow();  // [mapedge]
    skyDraw.Draw(view, camera, skyLight, haveMap_ ? sky_ : gfx::Texture{}, clouds.Picture());  // where nothing solid is
    if (streamNow_) {  // [stream] the streams as water (stream_water.h): over what is solid, under the sea, seeing through to a copy
      Stage("stream water");
      // (only with a stream in the view: the whole scene was copied for them every frame, anywhere on a map that has one)
      const std::function<bool(uint32_t)> standing = [this](uint32_t key) { return key < props_.size() && props_[key].model != nullptr; };
      if (!streams.InView(view, standing)) {
        streams.drawn = streams.triangles = 0;
      } else if (post.CopyBehind()) {
        post.BeginColorOnly();
        lights.Bind();
        device_->SetTexture(kShadowMapSlot, shadows.Map());
        device_->SetTexture(kLampShadowSlot, lights.ShadowMap());
        streams.Draw(view, camera, post.Behind(), post.Depth(), terrain.HeightTexture(), terrain.HeightUnit(), static_cast<float>(map.width),
                     static_cast<float>(map.height), standing);
        post.ContinueScene();
        lights.Bind();
      }
    }
    // [fxmirror] the effects' mirror image for the water (fx_mirror.h): what is drawn after the water, drawn mirrored about
    // its level into a picture of its own first, in the order the scene draws them (the shields' bubbles, beams and
    // trails, the volume blasts, the particles); only while there is something of them, and the eye is above the water
    water.fxMirror = {};
    if (waterFxMirror && look == Look::Modern && map.water.present && !sidePicture && view.eye.y > map.water.elevation + 0.05f) {
      const bool bands = hide.find("bands") == std::string::npos && ribbons.Any();
      const bool sparks = hide.find("particles") == std::string::npos && particles.Gathered() > 0;
      const bool bubbles = energy.Any();
      if (bands || sparks || volumesDrawn_ || bubbles) {
        Stage("effects mirrored in the water");
        const View mirrored = fxMirror.Begin(view, map.water.elevation, post.Depth(), camera.zNear);
        lights.Bind();
        if (bubbles) energy.DrawMirror(mirrored, fxMirror);
        if (bands) ribbons.DrawMirror(mirrored, fxMirror);
        if (volumesDrawn_) volumes.DrawMirror(mirrored, fxMirror);
        if (sparks) {
          if (litSmokeNow_) {  // (lit smoke reads the lights, the shadow maps, the clouds' and the smoke's shadows: as its own stage)
            lights.Bind();
            device_->SetTexture(kShadowMapSlot, shadows.Map());
            device_->SetTexture(kLampShadowSlot, lights.ShadowMap());
            device_->SetTexture(kCloudShadowSlot, cloudShadowsNow);
            device_->SetTexture(kSmokeShadowSlot, smokeNow_ ? smokeMap.Map() : gfx::Texture{});
          }
          particles.DrawMirror(mirrored, fxMirror);
        }
        fxMirror.End();
        post.ContinueScene();
        lights.Bind();
        water.fxMirror = fxMirror.Picture();
      }
    }
    Stage("water");
    // the water: the modern look's sees through to a copy of the picture as it is now
    if (look == Look::Modern && map.water.present && post.CopyBehind()) {
      post.BeginColorOnly();
      lights.Bind();
      device_->SetTexture(kShadowMapSlot, shadows.Map());
      device_->SetTexture(kLampShadowSlot, lights.ShadowMap());
      water.SetGround(terrain.HeightTexture(), terrain.HeightUnit());  // [floatfoam] (no foam slab under what floats)
      inStrips(each(water.LeanShown()), [&] { water.DrawModern(view, camera, post.Behind(), post.Depth()); });
      // [hulls] (what the waves leave on the ships' hulls above the water: hull_wash.h; only with the lifted ocean and its hulls)
      hullWash.Draw(view, camera, post.Depth(), water.ocean, terrain.HeightTexture(), terrain.HeightUnit(), static_cast<float>(map.width),
                    static_cast<float>(map.height), map.water.elevation);
      post.ContinueScene();
      lights.Bind();
    } else {
      water.Draw(view);
    }
    if (streamNow_) {  // [stream mouth] the streams' white water, after the sea: it lies on the sea where a stream runs into it
      Stage("stream white water");
      post.BeginColorOnly();
      lights.Bind();
      device_->SetTexture(kShadowMapSlot, shadows.Map());
      device_->SetTexture(kLampShadowSlot, lights.ShadowMap());
      streams.Draw(view, camera, gfx::Texture{}, post.Depth(), terrain.HeightTexture(), terrain.HeightUnit(), static_cast<float>(map.width),
                   static_cast<float>(map.height), [this](uint32_t key) { return key < props_.size() && props_[key].model != nullptr; }, true);
      post.ContinueScene();
      lights.Bind();
    }
    // the campaign's objective areas over the water: on its surface (Decals::AddWater), and the units' marks there ([seamarks])
    if (decals.AnyWater() && map.water.present && hide.find("decals") == std::string::npos) {
      post.BeginColorOnly();
      lights.Bind();
      decals.ride = water.ocean.Lifted() ? &water.ocean : nullptr;  // [whitecaps] (on the lifted waves)
      decals.Draw(view, camera, post.Depth(), clock_, true);
      post.ContinueScene();
      lights.Bind();
    }
    if (drawOnWater.Any()) drawOnWater.Flush(view);  // [waterguide]
    if (ranges.Any() && map.water.present) {
      post.BeginColorOnly();
      ranges.Lay(view, camera, post.Depth(), true);
      post.ContinueScene();
      lights.Bind();
    }
    if (horizonNow_) {  // [horizon] on the far sea: the floes and the clouds' shadows, then the fog banks and the showers
      Stage("horizon: on the water");
      horizon.ride = water.ocean.Lifted() ? &water.ocean : nullptr;  // [whitecaps] (the floes on the lifted waves)
      horizon.DrawOnWater(view);
      Stage("horizon: in the air");
      post.BeginColorOnly();
      horizon.DrawInAir(view, post.Depth(), terrain.HeightTexture(), terrain.HeightUnit());
      post.ContinueScene();
      lights.Bind();
    }
    if (sunlight.ShaftsNow() && air.Volume()) {  // [sunlight] the light shafts in the low band over the ground (sunlight.h)
      Stage("light shafts");
      sunlight.outside = air.outside, sunlight.outsideUnit = air.outsideUnit;  // [airland]
      std::copy(air.outsideGrid, air.outsideGrid + 4, sunlight.outsideGrid);
      sunlight.March(view, camera, post.Depth(), terrain.HeightTexture(), shadows.Map(), air.Volume(), cloudShadowsNow,
                     smokeNow_ ? smokeMap.Map() : gfx::Texture{}, air.DustNow(), groundMiddle_, air.thinsOver, air.sunInAir, air.sunForward);
      Stage("light shafts: laid");
      post.BeginColorOnly();
      sunlight.Lay(view, post.Depth());
      post.ContinueScene();
      lights.Bind();
    }
  } else {
    draw.Flush(view);
    skyDraw.starry = starryNight ? 1.0f : 0.0f;  // [starry]
    skyDraw.Draw(view, camera, skyLight, haveMap_ ? sky_ : gfx::Texture{});
  }
  // motion: from the depth of everything solid and the water, and the models that moved of themselves
  if (meshes.motion) {
    Stage("motion");
    motion.Build(view, post.Depth(), motionView == 4 ? nullptr : &meshes);  // (4: for checking, the camera's part alone)
    if (grassNow_ && plantMotion && motionView != 4)  // [leftover] the ground cover's own motion, over it
      grass.DrawMotion(view, motion.Texture(), post.Depth(), motion.Now(), motion.Before(), motion.TimeBefore());
    if (leavesNow_ && motionView != 4)  // [groundfix] the falling leaves' own motion, over it
      leaves.DrawMotion(view, motion.Texture(), post.Depth(), motion.Now(), motion.Before(), terrain.HeightTexture(), terrain.HeightUnit());
    // (the solid scene and the water, for the upscaler's reactive mask: only where something reads it, the upscaler or
    // the mask's own view; the motion alone, for the blur or the generated frames, copied the whole scene for nothing)
    if (temporalNow_ || motionView == 5) post.KeepOpaque();
    if (temporalNow_ && decals.AnyChanged() && post.BeginKept()) {  // [markwhole] selection marks just come, moved or gone
      lights.Bind();
      decals.ride = haveMap_ && map.water.present && water.ocean.Lifted() ? &water.ocean : nullptr;
      decals.DrawChanged(view, camera, post.Depth(), clock_);
    }
    post.ContinueScene();
    lights.Bind();
  }
  if (decals.AnyInAir() && hide.find("decals") == std::string::npos) {  // [seamarks] the flying units' selection marks
    Stage("marks in the air");
    post.BeginColorOnly();
    lights.Bind();
    decals.DrawInAir(view, camera, post.Depth(), clock_);
    post.ContinueScene();
    lights.Bind();
  }
  // what is see-through (shields' bubbles, frames of light): over everything solid and the water
  if (plasma.Any()) {  // [plasma] (before the shields' bubbles, which bend what is behind them)
    Stage("plasma balls");
    plasma.Draw(view);
  }
  if (energy.Any()) {  // [energy shields] the bubbles of energy first (energy_shields.h): they bend what is behind them
    Stage("energy shields");
    energy.SetGround(haveMap_ ? terrain.HeightTexture() : gfx::Texture{}, static_cast<float>(map.width), static_cast<float>(map.height),
                     terrain.HeightUnit());  // [clearshell] (what stands off it is not bent)
    energy.seaLevel = haveMap_ && map.water.present ? map.water.elevation : -1e9f;  // [deepshell]
    energy.Draw(view, &post);
    lights.Bind();
  }
  Stage("see-through (shields)");
  // [stealthlook] a cloaked unit's body bends the scene as it stands now
  if (cloakedNow_ && post.CopyBehind()) {
    post.ContinueScene();
    lights.Bind();
    meshes.cloakBehind = post.Behind();
  }
  meshes.ghostTurn = 1;  // [formlook] (the ghosts after the effects, below)
  meshes.Draw(view, environment_, false, true);
  meshes.ghostTurn = 0;
  meshes.cloakBehind = {};
  // (with `unexplored` what the interface itself stands on the ground - the marks of an order, pings, the building about to be
  // placed - comes after the fog of war's pass: before it, it was black with the ground never seen)
  const bool marksOverFog = MarksOverFog();
  const auto drawPlaced = [&] {
    if (!placed.empty() || placedDraw.AnyTaken())  // [pings] (and the CommandFeedback models taken: placed.h)
      placedDraw.Draw(view, placed, lights.night, PlacedMeshes::DepthPull(camera.zNear, placing.distance));
  };
  if (!marksOverFog) drawPlaced();
  if (glowNow_) {  // [glowlight] the picture as it is before the fire, the shots and the sparks
    // (after the shields: a dome under fire fills much of the picture, lit the ground round it white and hid what stood in it)
    if ((hide.find("bands") == std::string::npos && (ribbons.Any() || ribbons.tracks.Any())) || (hide.find("particles") == std::string::npos && particles.Gathered() > 0) || volumesDrawn_ ||
        exhaustsDrawn_ || (buildNow_ && build.Busy()) || wildlifeNow_) {
      Stage("light of effects: before them");
      const bool samples = gSceneSamples > 1;
      if (!samples || post.CopyBehind()) glow.Before(view, samples ? post.Behind() : post.Color());
      post.ContinueScene();
      lights.Bind();
    } else {
      glow.Nothing();
    }
  }
  Stage("wakes, beams, trails");
  // beams and trails, then particles: over everything solid and the water, by the scene's depth
  wakes.ride = water.ocean.Lifted() ? &water.ocean : nullptr;  // [lift] (the wakes ride the lifted waves)
  wakes.churn = water.ocean.churn;  // [foamloop] (with the foam patches)
  wakes.churnShare = water.ocean.patches ? water.ocean.foamPatches : 0.0f;
  wakes.Draw(view);
  ribbons.pixelScale = photoPixel;  // (photofix: a photo's frame as the window shows it)
  if (hide.find("bands") == std::string::npos) ribbons.Draw(view);
  if (wildlifeNow_) {  // the fireflies, with what glows
    Stage("wildlife: fireflies");
    wildlifeDraw.DrawFireflies(view);
  }
  if (buildNow_ && build.Busy() && !extraView) {  // ([views] once a frame) (buildfx: the build sparks moved on, bouncing off the scene's depth: it dispatches)
    Stage("build sparks");
    build.Simulate(view, camera, post.Depth(), terrain.HeightTexture(), terrain.HeightUnit(), static_cast<float>(map.width),
                   static_cast<float>(map.height), haveMap_ && map.water.present ? map.water.elevation : -1e9f);
  }
  {
    // lamps' shafts and particles go into the scene's colour alone: they test the scene's depth
    // themselves and fade where they meet something solid
    post.BeginColorOnly();
    if (volumesDrawn_) {  // (volume explosions) the volumes, before the particles: a blast's sparks and smoke over them
      Stage("volume blasts");
      volumes.Draw(view, post.Depth(), camera.zNear);
    }
    if (buildNow_ && hide.find("particles") == std::string::npos) build.Draw(view, post.Depth(), camera);  // (buildfx: the sparks)
    if ((planetMist_ > 0 || planetSteam_ > 0) && planetWeather && look == Look::Modern && view.constants.skyZenith[3] > 0.5f)
      planetAir.DrawVapour(view, camera, post.Depth(), planetMist_, planetSteam_);  // [planetair]
    Stage("lamp shafts");
    shafts.Draw(view, post.Depth(), camera.zNear);
    if (exhaustsDrawn_ && hide.find("bands") == std::string::npos) {  // (unitsfx: the real exhausts' plumes)
      Stage("exhausts");
      exhausts.Draw(view, post.Depth(), camera.zNear);
    }
    if (blastsNow_ && blastDust) {  // the blasts' dust, under the game's own fire and smoke
      Stage("blasts' dust");
      blasts.DrawDust(view, post.Depth(), camera.zNear, terrain.HeightTexture(), terrain.HeightUnit(), terrain.GroundColours(),
                      static_cast<float>(map.width), static_cast<float>(map.height));
    }
    if (dustNow_ && dust.Above()) {  // movement dust's spray and contrails (movement_dust.h), over the water and the sky
      Stage("movement dust: spray, contrails");
      if (litSmokeNow_) lights.Bind();
      dust.DrawAbove(view, post.Depth(), camera.zNear, terrain.HeightTexture(), terrain.HeightUnit(), terrain.GroundColours(),
                     static_cast<float>(map.width), static_cast<float>(map.height), litSmokeNow_);
    }
    if (surfNow_ && water.surf.AnySpray()) {  // [surf] the spray off the rocks and the ships' bows (surf.h), over the water
      Stage("surf: spray");
      if (litSmokeNow_) lights.Bind();
      water.surf.DrawSpray(view, post.Depth(), camera.zNear, litSmokeNow_);
    }
    Stage("particles");
    if (hide.find("particles") == std::string::npos) {
      if (litSmokeNow_) {  // (lit smoke reads the lights, the shadow maps, the clouds' and the smoke's shadows)
        lights.Bind();
        device_->SetTexture(kShadowMapSlot, shadows.Map());
        device_->SetTexture(kLampShadowSlot, lights.ShadowMap());
        device_->SetTexture(kCloudShadowSlot, cloudShadowsNow);  // [sunlight]
        device_->SetTexture(kSmokeShadowSlot, smokeNow_ ? smokeMap.Map() : gfx::Texture{});
      }
      particles.Draw(view, post.Depth(), camera.zNear);
      // those that bend what is behind them (the shimmer over heat): with the picture as it is now
      if (particles.Bending() && post.CopyBehind()) {
        post.BeginColorOnly();
        particles.DrawBending(view, post.Behind(), post.Depth(), camera.zNear);
      }
      // heat shimmer: the air over what is hot, bending the picture as it is now
      if (particles.heat && particles.PrepareHeat(view)) {
        Stage("heat shimmer");
        if (post.CopyBehind()) {
          post.BeginColorOnly();
          particles.DrawHeat(view, post.Behind(), post.Depth(), camera.zNear);
        }
      }
    }
    if (exhaustsDrawn_ && exhausts.PrepareHaze(view)) {  // (unitsfx: the heat haze behind the drives, bending the picture as it is now)
      Stage("exhausts' haze");
      if (post.CopyBehind()) {
        post.BeginColorOnly();
        exhausts.DrawHaze(view, post.Behind(), post.Depth(), camera.zNear);
      }
    }
    post.ContinueScene();
    lights.Bind();
  }
  if (glowNow_ && glow.Begun()) {  // [glowlight] what they added lights the next frame's surfaces
    Stage("light of effects");
    const bool samples = gSceneSamples > 1;
    if (timeOfDay >= 0) glow.daylight = skyLight.daylight;  // [glowroom]
    if (!samples || post.CopyBehind()) glow.After(view, camera, samples ? post.Behind() : post.Color(), post.Depth());
    post.ContinueScene();
    lights.Bind();
  }
  const auto drawGhosts = [&] {  // [formlook] the interface's ghosts, over the smoke and the fire as the original's
    Stage("ghosts");
    // [formsee] (a held formation's places go by how bright it is behind them)
    if (std::any_of(ghosts.begin(), ghosts.end(), [](const Ghost& g) { return g.formation; }) && post.CopyBehind()) {
      post.ContinueScene();
      lights.Bind();
      meshes.cloakBehind = post.Behind();
    }
    meshes.ghostTurn = 2;
    meshes.Draw(view, environment_, false, true, 2);  // (2: no scenery to test again)
    // [ghoststeady] (Chris's big test of 2026-12-29: "while holding a building to be built there is very light flickering
    // like anti aliasing isn't on") The temporal upscaler took the ghosts, drawn after what it keeps as the solid scene, for
    // something that changes in every frame, and let go of the frames before on them: their edges came raw, jumping with
    // the jitter. Ghosts that stand as they stood the frame before are drawn over the kept picture too, as the fog of war
    // is. One that has moved since, or seen by a camera that has: as before, so that it draws no trail (what lies under the
    // ghosts tells how far each pixel moved). Their order does not count: the interface's may change from frame to frame.
    if (temporalNow_) {
      const auto add = [](uint64_t* sum, const void* data, size_t size) {
        for (size_t i = 0; i < size; ++i) *sum = (*sum ^ static_cast<const unsigned char*>(data)[i]) * 1099511628211ull;
      };
      uint64_t now = 1469598103934665603ull;
      add(&now, &motion.Now(), sizeof(Mat4));
      for (const Ghost& g : ghosts) {
        uint64_t one = 1469598103934665603ull;
        add(&one, g.blueprint.data(), g.blueprint.size());
        const float at[7] = {g.position.x, g.position.y, g.position.z, g.heading, g.tint.x, g.tint.y, g.tint.z};
        add(&one, at, sizeof(at));
        now += one;
      }
      if (now == ghostsBefore_ && post.BeginKept(true)) {
        meshes.Draw(view, environment_, false, true, 2);
        post.ContinueScene();
      }
      ghostsBefore_ = now;
    }
    meshes.cloakBehind = {};
    meshes.ghostTurn = 0;
  };
  if (ghosts.empty()) {
    if (temporalNow_) ghostsBefore_ = 0;
  } else if (!marksOverFog) {
    drawGhosts();
  }
  Stage("rain, snow");
  // (cinecam) what falls is drawn in a box round what the game's camera looks at, as large as that is far off; a
  // cinematic camera's target may lie far ahead or in the air: its box is round the eye instead, a little ahead of
  // it, as large as the eye is high over the ground
  // (photomode: a photo's tile has the box of the whole photo, measured in its own pixels)
  const Camera fall = [&] {
    Camera c = placing;
    c.fovY = camera.fovY;
    if (!placing.cinematic) return c;
    const Vec3 eye = placing.Eye();
    const float ground = haveMap_ ? std::min(GroundHeight(eye.x, eye.z), eye.y) : eye.y;
    c.distance = std::clamp((eye.y - ground) * 1.5f + 20.0f, 25.0f, 560.0f);
    c.target = {eye.x - std::sin(placing.heading) * c.distance * 0.3f, ground, eye.z - std::cos(placing.heading) * c.distance * 0.3f};
    return c;
  }();
  falling.pixelScale = photoPixel;  // (photofix: in a photo's frame as the window shows it; else 1, 1)
  falling.cloudShadeNight = cloudShadeNight_;  // [nightsea]
  falling.underClouds = stormSunNow_;  // [rainunder] a storm's rain from under its cover (its pockets of sun dry)
  falling.underOverhead = rainUnderClouds;  // [rainover]
  falling.pictureShare = photoShare;
  // [fallsize] (under an upscaler the widths in the window's pixels) [fallpace]
  falling.windowShare = fallWindowSize && screenHeight_ > view.height ? static_cast<float>(view.height) / static_cast<float>(screenHeight_) : 1.0f;
  falling.steadyPace = fallSteadyPace;
  falling.highFade = fallFadeHigh;  // [fallhigh]
  if (view.constants.skyZenith[3] > 0.5f) falling.Draw(view, fall, rain, snow, litRain && look == Look::Modern);
  // [planetair] (the rain washes the ash out of the air; ash comes in slow waves of some minutes, never none)
  if (planetWeather && (planet.ash > 0 || planet.crystalDust > 0) && look == Look::Modern && view.constants.skyZenith[3] > 0.5f) {
    planetAir.pixelScale = falling.pixelScale;
    planetAir.windowShare = falling.windowShare;
    const float wave = 0.75f + 0.25f * static_cast<float>(std::sin(clock_ * 0.021) * std::cos(clock_ * 0.0083));
    planetAir.Draw(view, fall, planet.ash * wave * (1 - 0.9f * std::clamp(rain, 0.0f, 1.0f)), planet.crystalDust);
  }
  if (rainSplashes && look == Look::Modern && view.constants.skyZenith[3] > 0.5f && rain > 0) {  // (reading the depth)
    post.BeginColorOnly();
    lights.Bind();
    falling.DrawSplashes(view, fall, rain, post.Depth());
  }
  if (clouds.Zoomed()) {  // (cloudzoom) the clouds the eye has risen into or above, over all that lies under them (cloud_zoom.h)
    Stage("clouds over the scene (cloud zoom)");
    post.BeginColorOnly();
    cloudZoomDraw.Lay(view, clouds.Picture(), post.Depth(), clouds.DeepNow() ? &camera : nullptr);
  }
  Stage("fog of war");
  if (haveMap_ && sight.On() && sightShown) {  // the fog of war: what is not seen, darkened
    post.BeginColorOnly();
    sight.neverSeen = unexplored ? 0.0f : sight.darkness;  // (none of it: at 0.04 coasts and hills could still be read)
    sight.waterLevel = map.water.present ? map.water.elevation : -1e9f;
    sight.Draw(view, camera, post.Depth(), static_cast<float>(map.width), static_cast<float>(map.height));
    // (the same over the picture the temporal upscaler's reactive mask compares with: the fog of war stands still)
    if (temporalNow_ && post.BeginKept()) sight.Draw(view, camera, post.Depth(), static_cast<float>(map.width), static_cast<float>(map.height));
    // [nukefog] what it took of the volumes by what lies behind them, given back
    if (volumesDrawn_ && volumes.DrawFog(post.Behind(), view, post.Depth(), camera.zNear, &sight, camera, static_cast<float>(map.width), static_cast<float>(map.height))) {
      post.BeginColorOnly();
      volumes.FogLay(post.Behind());
    }
    if (marksOverFog) {
      if (ranges.Any()) {
        post.BeginColorOnly();
        ranges.LayOnBlack(view, camera, post.Depth(), sight.Map(), static_cast<float>(map.width), static_cast<float>(map.height));
        if (temporalNow_ && post.BeginKept())
          ranges.LayOnBlack(view, camera, post.Depth(), sight.Map(), static_cast<float>(map.width), static_cast<float>(map.height));
      }
      post.ContinueScene();
      lights.Bind();
      if (drawOnBlack.Any()) {
        drawOnBlack.Flush(view, temporalNow_);
        if (temporalNow_) {  // (over the kept picture too: they stand still, as the fog does)
          if (post.BeginKept(true)) drawOnBlack.Flush(view, true);
          post.ContinueScene();
          lights.Bind();
        }
      }
      drawPlaced();
      if (!ghosts.empty()) drawGhosts();
    }
  }
  drawOnBlack.Clear();
  if (haveMap_ && playable[2] > playable[0]) {  // what lies beyond the part of the map that can be played now
    post.BeginColorOnly();
    sight.DrawBoundary(view, camera, post.Depth(), playable, static_cast<float>(map.width), static_cast<float>(map.height), BeyondShown());
    if (temporalNow_ && post.BeginKept())
      sight.DrawBoundary(view, camera, post.Depth(), playable, static_cast<float>(map.width), static_cast<float>(map.height), BeyondShown());
  }
  if (outlinesNow_ && outlines.marked) {  // units seen behind what hides them (hidden_outlines.h): what of them is hidden
    Stage("hidden outlines' masks");
    outlines.SetGround(haveMap_ ? terrain.HeightTexture() : gfx::Texture{}, static_cast<float>(map.width), static_cast<float>(map.height), terrain.HeightUnit());
    outlines.Masks(&meshes, screenView_, post.Depth(), view.width, view.height, camera.zNear, temporalNow_);
  }
  Stage("finishing (exposure, bloom)");
  post.shown = !meshes.motion ? gfx::Texture{} : motionView == 5 ? post.Reactive([&] { falling.DrawReactive(view); planetAir.DrawReactive(view); cloudZoomDraw.DrawReactive(view, clouds, motion.Texture(), post.Color()); }) : motion.Check(motionView, view, post.Color());
  if (rayView && rays.Available() && !post.shown) {  // the ray tracing scene's check view (RaysReady above)
    Stage("ray tracing check view");
    lights.Bind();
    post.shown = rays.Check(view, terrain.NormalMap(), terrain.GroundColours());
  }
  if (temporalNow_ && !post.shown) {  // FSR 3: up to the screen's size from this frame and the ones before
    Stage("temporal upscale (FSR 3)");
    Fsr3::Inputs in;
    in.motion = motion.Texture();
    if (fallNoLocks && falling.WantsComposition())  // [falltrail] (while it snows; before Reactive, which ends the fall's masks)
      in.composition = post.Composition([&] { falling.DrawComposition(view); });
    {  // [fsrthin] (what is animated without motion: the water, and what came after the solid scene; before Reactive)
      Vec3 right, up, back;
      camera.Axes(&right, &up, &back);
      const float axes[12] = {right.x, right.y, right.z, std::tan(camera.fovY * 0.5f),
                              up.x, up.y, up.z, static_cast<float>(view.width) / static_cast<float>(std::max(view.height, 1)),
                              back.x, back.y, back.z, camera.zNear};
      // (the water's level with a unit of reach for the swell and the surf's run up the sand; what came after the solid
      // scene from a change of 0.02, a tenth of where the reactive mask begins; the ground and what lies within a
      // fifth of a unit of it: grass, stones. It was half a unit: that took the feet and lower legs of units for ground, and
      // their edges blinked with the jitter)
      if (fsr3Steady)
        in.animated = post.Animated(view, axes, camera.Eye().y, haveMap_ && map.water.present ? map.water.elevation + 1.0f : -1e9f, 0.02f,
                                    haveMap_ ? terrain.HeightTexture() : gfx::Texture{}, static_cast<float>(map.width),
                                    static_cast<float>(map.height), terrain.HeightUnit(), 0.2f);
      in.steady = fsr3Steady;
    }
    in.reactive = post.Reactive([&] { falling.DrawReactive(view); planetAir.DrawReactive(view); cloudZoomDraw.DrawReactive(view, clouds, motion.Texture(), post.Color()); });  // ([rainreactive] [cloudsmear])
    in.jitterX = motion.jitterX;
    in.jitterY = motion.jitterY;
    in.exposure = view.constants.look > 0.5f ? view.constants.modern[2] : 1.0f;
    in.cameraNear = camera.zNear;
    in.fovY = camera.fovY;
    in.frameSeconds = frameSeconds_;
    in.reset = temporalCut_;
    in.sharpness = upscaler.sharpness;
    post.UpscaleTemporal(&fsr3, in, screenWidth_, screenHeight_);
    Stage("finishing at the screen's size (exposure, bloom)");
  }
  // (cinecam) the lens's depth of field, on the finished light, before the glow and the tone curve (Post::beforeFinish)
  if (lens.on && lens.strength > 0.001f && !sidePicture && !extraView && !dof.Failed()) {  // ([views] the first view's alone)
    dof.waterLevel = haveMap_ && map.water.present ? map.water.elevation : -1e9f;
    post.beforeFinish = [this](gfx::Texture picture, int width, int height, gfx::Texture depth, int depthWidth, int depthHeight) {
      return dof.Apply(lens, camera, picture, width, height, depth, depthWidth, depthHeight, frameSeconds_, lensSnap_);
    };
  } else if (post.beforeFinish) {
    post.beforeFinish = nullptr;
  }
  // (photolook) the photographic look: its eye moved on only in the game's own frames (not in a photo or a picture
  // drawn between them), set at once after a cut or when the look comes on; no lens touches on a picture drawn
  // between (the minimap's ground), nor on a tile of a photo drawn in tiles (photoTiled: a vignette in each tile's
  // corners would be a pattern over the whole photo)
  const bool photoLookBefore = post.photoFinish != nullptr;
  post.photoFinish = nullptr;
  if (photoLook.on && look == Look::Modern && !photoFinish.Failed()) {
    // (photofix: a photo whose moment the window had not settled into yet meters its own frames, the eye set at once)
    photoFinish.Set(photoLook, photoMeter ? 1 / 60.0f : sidePicture || photo || extraView ? 0.0f : frameSeconds_,  // ([views] the first view's eye)
                    photoMeter || (lensSnap_ && !photo) || !photoLookBefore, !sidePicture && !photoTiled);
    post.photoFinish = &photoFinish;
  }
  post.Present(view, &upscaler, screenWidth_, screenHeight_);
  if (framegenNow_ && !sidePicture && !photo) {  // frame generation: the finished picture kept before the icons and the interface, and the rest
    Stage("frame generation: the finished picture kept");
    framegenIn_ = FrameGeneration::Inputs{};
    framegenIn_.hudless = post.KeepFinished(device_->WindowPicture(), device_->Width(), device_->Height());
    framegenIn_.depth = post.Depth();
    framegenIn_.motion = motion.Texture();
    framegenIn_.renderWidth = view.width;
    framegenIn_.renderHeight = view.height;
    framegenIn_.jitterX = temporalNow_ ? motion.jitterX : 0;
    framegenIn_.jitterY = temporalNow_ ? motion.jitterY : 0;
    framegenIn_.cameraNear = camera.zNear;
    framegenIn_.fovY = camera.fovY;
    framegenIn_.frameSeconds = frameSeconds_;
    framegenIn_.reset = framegenCut_;
    framegenReady_ = framegenIn_.hudless && framegenIn_.depth && framegenIn_.motion;
  }
  if (outlines.drawn && !post.shown) {  // the hidden units' outlines, on the finished picture (after frame generation's kept one)
    Stage("hidden outlines");
    outlines.Draw();
  }
  Stage("icons, bars");
  // (cinecam: no strategic symbols for a cinematic camera: every unit far off toward the horizon would stand there as one)
  icons.showSymbols = iconsOn && !camera.cinematic;
  if (!photo || warmAll) icons.Draw();  // on the finished picture, as the original draws them (and the life bars; cinecam: none on a photo; [session] warmAll)
  if ((!sidePicture || extraView) && !photo && (!orders.legs.empty() || !orders.marks.empty())) {  // ([views] in every view)
    Stage("order lines");  // ([iconrules] over the icons and the bars, as the original: 0x86ee69 the icons, 0x86ef29 the lines)
    orders.Draw(screenView_, clock_ * 10);
  }
  TakeMomentOut();  // (photomode: between frames the game's own hour and weather again)
  CpuTimes::Part(nullptr);
}

// At the frame's end (the device calls it, gfx.h): the picture between the frame before and this one, from what
// Render kept and the window's finished picture with the icons and the interface on it. False: the frame is shown
// alone (no world drawn this frame, or a cut).
bool World::MakeBetween() {
  if (!framegenReady_) return false;
  framegenReady_ = false;
  const gfx::Texture between = device_->BetweenPicture();
  if (!between) return false;
  FrameGeneration::Inputs in = framegenIn_;
  in.present = device_->WindowPicture();
  device_->Mark("frame generation");
  framegen.Run(in, between, device_->Width(), device_->Height());
  return !in.reset;
}

bool World::RaysReady() {
  if (!raysTried_) {  // (its shaders, the first time: where the device has no ray tracing, never again)
    raysTried_ = true;
    std::string why;
    if (!rays.Init(&why)) fprintf(stderr, "render: ray tracing cannot be used (%s)\n", why.c_str()), raysWhy_ = why;  // ([cardlog] TellLooks)
  }
  if (rays.Available() && !raysGround_ && haveMap_) {
    rays.SetGround(map);
    raysGround_ = true;
  }
  return rays.Available();
}

// [cardlog] (world.h) Each look that depends on what the card can: asked for or not, and when asked and not drawn, why (a number
// for the key, the words only when said). What falls back to what is decided elsewhere, as before; this only says it.
void World::TellLooks() {
  enum Why : int { kDrawn, kClassic, kNoRays, kRayScene, kNoRayShaders, kBounceFailed, kSamples, kMotionView, kFsr3Failed, kFramegenFailed, kNoIndirect };
  struct Said {
    const char* name;
    bool asked;
    int why;
    const char* instead;
  };
  const bool modern = look == Look::Modern;
  const bool cardRays = device_->RayTracing();
  // (the ray tracing looks: in the order their own conditions are tried, Begin's above)
  const auto rayWhy = [&](bool drawn, bool needsShaders) {
    return drawn ? kDrawn : !modern ? kClassic : !cardRays ? kNoRays : needsShaders && !RayShadersOn() ? kNoRayShaders
           : raysTried_ && !rays.Available() ? kRayScene : kDrawn;
  };
  const Said said[] = {
      {"ray reflections", rayReflections, rayWhy(reflectNow_, true),
       "the water mirrors the sky and what the picture itself shows (the march over the screen: nothing that is off the screen, the "
       "far islands not at all), and smooth metal and wet ground mirror the sky alone"},
      {"the small lights' shadows by rays", rayLightShadows, rayWhy(lightRaysNow_, true),
       lampShadows ? "the flashes, shots and fires light what they reach without shadows; the nearest lamps keep their shadow maps (lamp shadows)"
                   : "the flashes, shots, fires and lamps light what they reach without shadows (lamp shadows are off too)"},
      {"bounce light", bounceLight,
       bounceNow_ ? kDrawn : rayWhy(false, false) != kDrawn ? rayWhy(false, false) : bounceTried_ && !bounceMade_ ? kBounceFailed : kDrawn,
       "the sky's fitted light round about: no light thrown back by the ground, the hills and what stands on them"},
      {"the ray tracing check view", rayView, rayView && rays.Available() ? kDrawn : !cardRays ? kNoRays : raysTried_ ? kRayScene : kDrawn,
       "the ordinary picture"},
      {"FSR 3 (the temporal upscaler)", temporalUpscale,
       temporalNow_ ? kDrawn : gSceneSamples > 1 ? kSamples : motionView > 0 ? kMotionView : fsr3State_ < 0 ? kFsr3Failed : kDrawn,
       upscale < 0.999f ? "FSR 1 brings the smaller scene up to the window (sharpened, without the frames before)"
                        : "the scene drawn at the window's size, without an upscaler"},
      {"frame generation", frameGeneration, framegenState_ < 0 ? kFramegenFailed : gSceneSamples > 1 ? kSamples : motionView > 0 ? kMotionView : kDrawn,
       "each frame shown once, as made (half the pictures a second of frame generation)"},
      {"the still scenery picked on the card", cardScenery > 0, cardScenery > 0 && !device_->IndirectDraws() ? kNoIndirect : kDrawn,
       "the processor picks the scenery (the same picture)"},
      {"the sun's shadow worked out once a pixel", shadowMask, shadowMask && !device_->IndirectDrawsLater() ? kNoIndirect : kDrawn,
       "each surface works out the sun's shadow itself (the same picture)"},
  };
  uint64_t key = modern ? 1 : 2;
  for (const Said& s : said) key = key * 16 + (s.asked ? static_cast<uint64_t>(s.why) + 1 : 0);
  if (key == looksKey_) return;
  const bool first = looksKey_ == ~uint64_t{0};
  looksKey_ = key;
  const auto reason = [&](int why) -> std::string {
    switch (why) {
      case kClassic: return "the classic look is on (this is a look of the modern look)";
      case kNoRays: return "this card has no ray tracing: " + device_->RayTracingWhyNot();
      case kRayScene: return "the ray tracing scene could not be made (" + raysWhy_ + ")";
      case kNoRayShaders: return "the surfaces' shaders were built without rays when the map opened (it was switched on after: from the next map opened)";
      case kBounceFailed: return "its probes could not be made (" + bounceWhy_ + ")";
      case kSamples: return "the scene has several samples a pixel (MSAA), which it does not take";
      case kMotionView: return "a check view of the motion is on";
      case kFsr3Failed: return "its passes could not be made (" + fsr3Why_ + ")";
      case kFramegenFailed: return "it could not be made or shown (" + framegenWhy_ + ")";
      case kNoIndirect: return "this device has no indirect draws";
      default: return "drawn";
    }
  };
  printf("render: looks: %s (the looks that depend on the card, %s; the device: %s on %s, ray tracing %s)\n", first ? "as the map's first frame is drawn" : "changed",
         modern ? "the modern look" : "the classic look", device_->BackendName(), device_->AdapterName().c_str(), cardRays ? "yes" : "no");
  std::string drawn, notAsked;
  int fallbacks = 0;
  for (const Said& s : said) {
    if (!s.asked) {
      notAsked += (notAsked.empty() ? "" : ", ") + std::string(s.name);
    } else if (s.why == kDrawn) {
      drawn += (drawn.empty() ? "" : ", ") + std::string(s.name);
    } else {
      ++fallbacks;
      printf("render: looks: %s asked for, NOT drawn: %s; in its place: %s\n", s.name, reason(s.why).c_str(), s.instead);
    }
  }
  printf("render: looks: drawn as asked: %s\n", drawn.empty() ? "none of them" : drawn.c_str());
  printf("render: looks: not asked for: %s\n", notAsked.empty() ? "none of them" : notAsked.c_str());
  printf("render: looks: %d asked for and drawn otherwise\n", fallbacks);
  if (first) {  // (and once, the card's shaders and memory as the map's first frame is drawn)
    printf("render: card: %s\n", gfx::ShaderWorkLine().c_str());
    uint64_t budget = 0, used = 0;
    if (device_->MemoryBudget(&budget, &used))
      printf("render: card: memory at the map's first frame: this program uses %.0f MB of the card's own; the budget it may use %.0f MB (the system's for "
             "this program, less what other programs hold now; with --card-memory scaled to it instead)\n", static_cast<double>(used) / (1 << 20),
             static_cast<double>(budget) / (1 << 20));
    else
      printf("render: card: memory at the map's first frame: this program uses %.0f MB (the budget is not known)\n",
             static_cast<double>(device_->MemoryInUse()) / (1 << 20));
  }
}

bool World::Project(Vec3 p, float* x, float* y) const {
  const Mat4& m = screenView_.constants.viewProj;  // (the scene's, without the temporal upscaler's jitter)
  const float w = m.m[3][0] * p.x + m.m[3][1] * p.y + m.m[3][2] * p.z + m.m[3][3];
  if (w <= 1e-4f) return false;
  *x = ((m.m[0][0] * p.x + m.m[0][1] * p.y + m.m[0][2] * p.z + m.m[0][3]) / w * 0.5f + 0.5f) * static_cast<float>(screenWidth_);
  *y = (0.5f - (m.m[1][0] * p.x + m.m[1][1] * p.y + m.m[1][2] * p.z + m.m[1][3]) / w * 0.5f) * static_cast<float>(screenHeight_);
  return true;
}

bool World::GroundAt(float x, float y, Vec3* hit) const {
  if (screenHeight_ <= 0) return false;
  const Ray ray = camera.PixelRay(x, y, static_cast<float>(screenWidth_), static_cast<float>(screenHeight_));
  if (haveMap_ && HitGround(map, ray, true, hit)) return true;
  return HitPlaneY(ray, camera.target.y, hit);
}

const World::Selection& World::SelectionOf(uint32_t blueprint, const std::string& id) {
  if (blueprint >= selections_.size()) selections_.resize(static_cast<size_t>(blueprint) + 1);
  Selection& s = selections_[blueprint];
  if (!s.known) {
    s.known = true;
    BpValue bp;
    if (!id.empty() && dust.readBlueprint && dust.readBlueprint(id, &bp)) {
      const float top = static_cast<float>(bp["SelectionMeshUseTopAmount"].NumberOr(1));
      s.top = top > 0 && top < 1 ? top : 1.0f;
      s.scaleX = std::max(0.05f, static_cast<float>(bp["SelectionMeshScaleX"].NumberOr(1)));
      s.scaleZ = std::max(0.05f, static_cast<float>(bp["SelectionMeshScaleZ"].NumberOr(1)));
    }
  }
  return s;
}

void World::UnitsAt(float x, float y, float tolerance, std::vector<uint32_t>* out) const {
  out->clear();
  if (screenHeight_ <= 0) return;
  const Mat4& m = screenView_.constants.viewProj;
  PickAnswer& last = pickAnswer_;  // [pickonce]
  if (last.known && last.stamp == pickablesStamp_ && last.listed == pickables_.size() && last.x == x && last.y == y && last.tolerance == tolerance &&
      last.width == screenWidth_ && last.height == screenHeight_ && std::memcmp(&last.viewProj, &m, sizeof m) == 0) {
    *out = last.units;
    return;
  }
  // [pickonce] A cheap look first: the four planes through the eye and the sides of the square round the point that a hit
  // must reach into (the tolerance and an icon's ten pixels, and one more for rounding). A unit whose box lies wholly
  // outside one of them (a sphere round `at` that holds its corners), and whose middle does too, cannot be hit.
  struct Plane {
    float a, b, c, d, length;
  } planes[4];
  {
    const float reach = std::fabs(tolerance + 10) + 1, width = static_cast<float>(screenWidth_), height = static_cast<float>(screenHeight_);
    const float right = (x + reach) / width * 2 - 1, left = (x - reach) / width * 2 - 1;
    const float bottom = 1 - (y + reach) / height * 2, top = 1 - (y - reach) / height * 2;
    auto plane = [&](int row, float edge, float sign) {  // (sign * (the row's value - edge * w): not below 0 inside)
      Plane q;
      q.a = sign * (m.m[row][0] - edge * m.m[3][0]), q.b = sign * (m.m[row][1] - edge * m.m[3][1]);
      q.c = sign * (m.m[row][2] - edge * m.m[3][2]), q.d = sign * (m.m[row][3] - edge * m.m[3][3]);
      q.length = std::sqrt(q.a * q.a + q.b * q.b + q.c * q.c);
      return q;
    };
    planes[0] = plane(0, right, -1), planes[1] = plane(0, left, 1);
    planes[2] = plane(1, bottom, 1), planes[3] = plane(1, top, -1);
  }
  auto outside = [&](Vec3 p, float radius) {
    for (const Plane& q : planes)
      if (q.a * p.x + q.b * p.y + q.c * p.z + q.d < -q.length * radius) return true;
    return false;
  };
  std::vector<std::pair<float, uint32_t>> hits;
  for (const Pickable& p : pickables_) {
    if (outside(p.centre, 0.01f)) {
      if (!p.boxed) continue;
      // (no farther from `at` than its farthest corner: the sum of the three sides' farther ends, never less)
      const float far = std::max(std::fabs(p.lo.x), std::fabs(p.hi.x)) + std::max(std::fabs(p.lo.y), std::fabs(p.hi.y)) +
                        std::max(std::fabs(p.lo.z), std::fabs(p.hi.z));
      // (a turn longer than 1, as a script may set one, stretches the box by up to twice its square less 1)
      const float turned = p.turn.x * p.turn.x + p.turn.y * p.turn.y + p.turn.z * p.turn.z + p.turn.w * p.turn.w;
      if (outside(p.at, far * std::max(1.0f, 2 * turned - 1) * 1.01f + 0.01f)) continue;
    }
    bool hit = false;
    float sx, sy;
    const bool shown = Project(p.at, &sx, &sy);
    if (p.boxed) {  // its selection box's corners on the screen: their bounds within the tolerance of the point
      float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
      int seen = 0;
      for (int k = 0; k < 8; ++k) {
        const Vec3 c{(k & 1) ? p.hi.x : p.lo.x, (k & 2) ? p.hi.y : p.lo.y, (k & 4) ? p.hi.z : p.lo.z};
        float cx, cy;
        if (!Project(p.at + Rotate(p.turn, c), &cx, &cy)) continue;
        ++seen;
        x0 = std::min(x0, cx), y0 = std::min(y0, cy), x1 = std::max(x1, cx), y1 = std::max(y1, cy);
      }
      hit = seen == 8 && x >= x0 - tolerance && x <= x1 + tolerance && y >= y0 - tolerance && y <= y1 + tolerance;
    }
    // far off, a unit is its strategic icon: its middle within about ten pixels (and the tolerance)
    float mx, my;
    if (!hit && Project(p.centre, &mx, &my)) {
      const float reach = 10 + tolerance;
      hit = (mx - x) * (mx - x) + (my - y) * (my - y) <= reach * reach;
      if (!shown) sx = mx, sy = my;
    }
    if (!hit) continue;
    if (!shown && !Project(p.centre, &sx, &sy)) continue;
    hits.push_back({(sx - x) * (sx - x) + (sy - y) * (sy - y), p.id});
  }
  std::sort(hits.begin(), hits.end());
  for (const auto& h : hits)
    if (std::find(out->begin(), out->end(), h.second) == out->end()) out->push_back(h.second);
  last.known = true, last.stamp = pickablesStamp_, last.listed = pickables_.size();
  last.x = x, last.y = y, last.tolerance = tolerance, last.width = screenWidth_, last.height = screenHeight_;
  last.viewProj = m;
  last.units = *out;
}

uint32_t World::UnitAt(float x, float y) const {
  if (screenHeight_ <= 0) return 0xffffffffu;
  // [pick] (ui request 43) the original's way: the selection boxes, the nearest to the point on the screen; the sphere test
  // below only where no unit's box is near (a unit without a box: one whose files cannot be read)
  {
    std::vector<uint32_t> hits;
    UnitsAt(x, y, 10, &hits);
    if (!hits.empty()) return hits.front();
  }
  const Ray ray = camera.PixelRay(x, y, static_cast<float>(screenWidth_), static_cast<float>(screenHeight_));
  // a far-away unit is its strategic icon: it can be hit within about ten pixels of its middle
  const float worldPerPixel = 2 * std::tan(camera.fovY * 0.5f) / static_cast<float>(screenHeight_);
  uint32_t best = 0xffffffffu;
  float bestAlong = 1e30f;
  for (const Pickable& p : pickables_) {
    if (p.boxed) continue;  // ([pick] those with a box are UnitsAt's alone)
    const Vec3 to = p.centre - ray.origin;
    const float along = Dot(to, ray.direction);
    if (along <= 0) continue;
    const float radius = std::max(p.radius * 0.8f, along * worldPerPixel * 10);
    const Vec3 off = to - ray.direction * along;
    if (Dot(off, off) > radius * radius) continue;
    // the nearest to the camera, measured where the ray enters the unit's sphere
    const float enters = along - std::sqrt(radius * radius - Dot(off, off));
    if (enters < bestAlong) {
      bestAlong = enters;
      best = p.id;
    }
  }
  return best;
}

void World::UnitsIn(float x0, float y0, float x1, float y1, std::vector<uint32_t>* out) const {
  out->clear();
  if (x0 > x1) std::swap(x0, x1);
  if (y0 > y1) std::swap(y0, y1);
  // [boxpick] (ui's list of 31 December) a unit is in it when its selection box reaches into it, as the original tests the box against
  // the four sides the rectangle spans from the eye (0x863f8e): not when all its corners lie beyond one side. One without a box: its middle.
  const Mat4& m = screenView_.constants.viewProj;
  const float wide = static_cast<float>(std::max(screenWidth_, 1)), high = static_cast<float>(std::max(screenHeight_, 1));
  const float left = 2 * x0 / wide - 1, right = 2 * x1 / wide - 1, top = 1 - 2 * y0 / high, bottom = 1 - 2 * y1 / high;
  for (const Pickable& p : pickables_) {
    if (p.boxed) {
      int beyond[5] = {0, 0, 0, 0, 0};
      for (int c = 0; c < 8; ++c) {
        const Vec3 at = p.at + Rotate(p.turn, Vec3{c & 1 ? p.hi.x : p.lo.x, c & 2 ? p.hi.y : p.lo.y, c & 4 ? p.hi.z : p.lo.z});
        const float cx = m.m[0][0] * at.x + m.m[0][1] * at.y + m.m[0][2] * at.z + m.m[0][3], cy = m.m[1][0] * at.x + m.m[1][1] * at.y + m.m[1][2] * at.z + m.m[1][3];
        const float cw = m.m[3][0] * at.x + m.m[3][1] * at.y + m.m[3][2] * at.z + m.m[3][3];
        beyond[0] += cx < left * cw, beyond[1] += cx > right * cw, beyond[2] += cy > top * cw, beyond[3] += cy < bottom * cw, beyond[4] += cw <= 1e-4f;
      }
      if (std::none_of(beyond, beyond + 5, [](int n) { return n == 8; })) out->push_back(p.id);
      continue;
    }
    float x, y;
    if (Project(p.centre, &x, &y) && x >= x0 && x <= x1 && y >= y0 && y <= y1) out->push_back(p.id);
  }
}

}  // namespace render
