// What every drawing pass is told about the current picture: the camera's matrices and position, the
// size of the picture, the time, the light and the shadow maps. Also the test "can this box be seen".
#pragma once
#include "camera.h"
#include "gfx.h"
#include "linalg.h"

namespace render {

// The scene is drawn into a target of this format (colours beyond 0..1 survive until the last pass).
inline constexpr gfx::Format kSceneFormat = gfx::Format::RGBA16F;
// Samples per pixel of the scene's picture (anti-aliasing: 1 off, 2, 4, 8). Set before any renderer
// builds its pipelines; every pipeline that draws into the scene is built for it.
inline int gSceneSamples = 4;
// The lit surfaces' shaders (the ground's, the models') built with ray tracing in them (RAYS, ray_scene.h's block),
// for reflections (World::rayReflections). As gSceneSamples, set before the world is made; only where the device
// has ray tracing.
inline bool gRayShaders = false;
// [bgload] For one thread, in place of gRayShaders (-1: gRayShaders): a world opened on a thread of its own behind the one
// drawn (WorldPicture::BeginMap) builds its shaders by its own choice while the drawn world keeps its.
inline thread_local int gRayShadersHere = -1;
// [warmtarget] Whether this thread's world has its surfaces' shaders built to trace rays: gRayShadersHere where set (a warm
// frame of a world opened behind, drawn on its loading thread), else gRayShaders.
inline bool RayShadersOn() { return gRayShadersHere >= 0 ? gRayShadersHere > 0 : gRayShaders; }
// Texture registers every scene shader may read; the frame code binds them, the renderers leave them alone.
inline constexpr int kLampShadowSlot = 27;   // the lamps' shadow maps (lights.h), one array layer per lamp
inline constexpr int kShadowMapSlot = 28;    // the sun's shadow maps, one array layer per cascade
inline constexpr int kEnvironmentSlot = 29;  // the sky as a cube map with mip levels (blurrier going down)
inline constexpr int kAirSlot = 30;          // light in the air (air.h), a volume over the view, when it is on
inline constexpr int kCloudShadowSlot = 31;  // the volumetric clouds' shadows (clouds.h), when they are on
inline constexpr int kSkyTableSlot = 32;     // the sky from tables (sky.h, Sky::SkyView): its view from the eye, when on
inline constexpr int kBounceLightSlot = 34;   // bounce light (bounce.h): the probes' light from every side
inline constexpr int kScreenLightSlot = kBounceLightSlot;  // [screenlight] (screen_light.h) in the probes' place: never both on
inline constexpr int kGlowLightSlot = 48;     // [glowlight] what the effects of the frame before light (glow_light.h)
inline constexpr int kBounceSightSlot = 35;   // how far each probe sees every way
inline constexpr int kBounceColumnsSlot = 36; // the ground's height under each column of probes
inline constexpr int kRaySceneSlot = 33;      // ray tracing (ray_scene.h): the scene's structure
inline constexpr int kRayInstancesSlot = 37;  // what each of its instances is
inline constexpr int kRayGroundSlot = 38;     // the ground's normals (39: its colours)
inline constexpr int kSmokeShadowSlot = 40;   // smoke's shadow (smoke.h): the smoke as the sun sees it, when it is drawn
// [mud ruts] (the ground's pass only, bound by Terrain::Draw as t0-t26 are, not by the frame code): deep tracks' mud,
// the map's mud material's albedo (41), normal (42), creases / roughness / height (43)
inline constexpr int kMudSlot = 41;
inline constexpr int kMaxCascades = 4;

// The two ways of lighting. Everything is drawn in either; the game's files are the same.
enum class Look { Original = 0, Modern = 1 };

// Laid out as the shaders' `View` constant buffer (register b0).
struct ViewConstants {
  Mat4 viewProj;
  float cameraPosition[3];
  float time;                // seconds, for animated surfaces
  float viewport[4];         // width, height, 1 / width, 1 / height
  float sunDirection[3];     // toward the sun
  float look;                // 0: the original's lighting, 1: the modern one
  float sunColor[3];         // the map's sun colour
  float lightMultiplier;     // the map's lighting multiplier
  float sunAmbience[3];
  float shadowsOn;           // 1 when the shadow maps are filled
  float shadowFill[3];
  float cascadeCount;
  float modern[4];           // x: sun strength, y: sky strength, z: exposure, w: share of the mirrored sky kept
  Mat4 shadowMatrix[kMaxCascades];     // world -> shadow map (x, y: where in the map; z: depth)
  float cascadeTexel[kMaxCascades];    // world size of one shadow-map texel, per cascade
  // The small lights' grid over the ground (lights.h): where its corner is (x, z), 1 / the size
  // of a square, and 1 when there are lights at all; then squares across, squares down, and the
  // row of the lights' buffer where the lights themselves begin.
  float lightGrid[4];
  float lightGridSize[4];
  // The computed sky (sky.h). Zenith and horizon: the sky's light overhead and at the horizon,
  // linear; zenith's w is 1 when the sky is computed at all (0: the map's sky pictures and sun are
  // what lights), horizon's w how much it is night. Glow: the light around the sun or moon; its w
  // is how bright the day is (for what has no lighting of its own). Body: toward the sun, w 1 when
  // the light that falls is the moon's.
  float skyZenith[4];
  float skyHorizon[4];
  float skyGlow[4];
  float skyBody[4];
  float skyMoon[4];  // toward the moon; w: 1 when the volumetric clouds are lit by it (SkyLight::cloudMoon)
  // The cloud layer: x how much of the sky it covers (0 none .. 1 all of it); y, z how far it has
  // drifted (world units); w how far its shapes have changed.
  float skyClouds[4];
  // The weather on surfaces and in the air (with a computed sky): x how wet things are, y how much
  // snow lies (both 0..1), z how thick the air is (the share of light lost per world unit), w the
  // most of a far thing the air may hide.
  float weather[4];
  // What falls just now: x how hard it rains, y how hard it snows (0..1), z a lightning's flash.
  // w: what the game's own glowing effects are multiplied by under a computed sky (0: by nothing).
  // They were made for the day's exposure; to an eye opened for the night they would be many
  // times brighter, and a faint ring of dust a white arc.
  float falling[4];
  // The mist that lies on low ground (with a computed sky): x how thick it is at its floor (the
  // share of light lost per world unit; 0: none), y the floor's height, z 1 / the height over
  // which it thins to 1/e, w the most of a thing it may hide.
  float mist[4];
  // A view for checking art (modern look): x says what every lit surface shows in place of its
  // lit colour: 0 nothing special, 1 its colour alone, 2 which way it faces, 3 how rough it is,
  // 4 how much of a metal, 5 how much of the sky's light its creases let in, 6 the sun's shadow,
  // 7 the small lights alone, 8 which of the sun's shadow maps each place uses, 9 which level of
  // detail each model is drawn at.
  float inspect[4];
  // The tracks in lying snow (tracks.h): x, y what a place's x and z are multiplied by to read the
  // picture of what is trodden; z: 1 = there is one.
  float tracksArea[4];
  // The world beyond the map's edge (terrain.h): x, y the map's width and height; z: 1 / how far
  // out the land and sea go on before they are lost in the distance (0: the map ends at its
  // edge); w: how much of its light the ground keeps just outside (the playable ground ends there).
  float beyond[4];
  // Light in the air (air.h): x 1 when its volume is drawn and every surface is seen through it in
  // place of the haze and mist formulas; y the nearest distance the volume holds; z log(farthest /
  // nearest); w the most of a far thing the air may hide.
  float air[4];
  // The volumetric clouds' shadows (clouds.h): x the clouds' underside (0: the layer's own shadows,
  // CloudShadow's formula); y, z the shadow picture's middle (world x, z); w 1 / the width it covers.
  float cloudShadow[4];
  // Soft shadows (lighting.h, SunShadow): x 1 = on; y how much wider a shadow's edge grows for each world
  // unit between what casts it and where it falls (the sun's size); z how far round a place what casts
  // its shadow is looked for, w the widest an edge may grow (both world units).
  float softShadows[4];
  // The temporal upscaler (fsr3.h, World::temporalUpscale): x what is added to the level of detail every
  // surface texture is read at (Sample, below), negative: read as for the screen's size and finer, since the
  // frames laid over each other see between the pixels drawn (0 without it); y the ground's anisotropic taps at most
  // (World::groundAniso; 0: the sampler's own).
  float temporal[4];
  // The sky from tables (sky.h, World::skyTables): x 1 when ComputedSky reads the sky's view table (kSkyTableSlot)
  // in place of the three fitted colours; y how much of it the clouds' grey takes, z that grey's brightness, w
  // how much of the night's own faint light there is. skyExtra: rgb what lightning adds for a moment; w 1: a cinematic
  // camera (cinecam.h), whose far distance goes over into the horizon's haze, not greyed (BeyondGrey).
  float skyTable[4];
  float skyExtra[4];
  // Bounce light (bounce.h): x 1 = every lit surface takes the probes' light in place of the sky's fitted light; y
  // the columns' spacing (world units); z, w the grid's first column's number across x and z (column c stands at
  // c * spacing). bounceLayers: the probes' heights over the ground in each column.
  float bounce[4];
  float bounceLayers[4];
  // Reflections by ray tracing (World::rayReflections; shaders built with RAYS): x 1 = on; y how far a mirrored ray
  // looks; z, w the map's width and height.
  float rayEffects[4];
  // Wet shorelines and caustics (World::waterDetail): x 1 = on; y the water's level (world y); z the height of the
  // band over it the waves have wetted; w how strong the bright net on a shallow bed is.
  float shore[4];
  // Light through leaves (World::leafLight): x 1 = leaves, grass blades and the plants' cards let through the sun's
  // light that falls on their far side (lighting.h, LeafLight); y how much.
  float leaves[4];
  // Smoke's shadow (smoke.h, World::litSmoke and smokeShadows): x 1 = what the sun lights takes it (lighting.h's
  // SunShadow); y the least spread of smoke along the light (in the map's heights); z what its optical depth is
  // multiplied by; w 1 = the map is drawn this frame (lit smoke reads it for its own shadow). smokeMatrix: world ->
  // the map (x, y where in it, 0..1; z the height along the light, over the camera's target).
  float smokeShadow[4];
  Mat4 smokeMatrix;
  // The small lights' shadows by rays (World::rayLightShadows; shaders built with RAYS, lighting.h's
  // SmallLightsTraced): x 1 = on; y the rays a place casts at most (1..4; more: one for every light, exact);
  // z a light's own size as a share of its radius (a beam's: w).
  float rayLights[4];
  // Winter water (World::winterWater, winter_water.h): x how far the water has gone over to its winter look with the
  // snow lying (0: not at all, the water exactly as without it; 1: all the way); y the water's level (world y); z, w
  // the map's width and height (the slush and thin ice at the shores fade out past the map's edge).
  float winterWater[4];
  // (beyondland) The world beyond the map's edge with a softer edge and land far off (World::beyondLand,
  // beyond_land.h): x 1 or more = on (lighting.h's BeyondFar dims past the edge little by little and lays a soft
  // shadow along it instead of a dark line; the fog of war goes on past the edge from what it is at the edge,
  // sight.cpp): over how many pixels that shadow fades; y over how many world units past the edge the ground dims;
  // z how dark the shadow is at the edge; w how much of its colour the ground loses. 0: off.
  float beyondLand[4];
  // [sunlight] Drifting cloud shadows and light shafts (sunlight.h; World::driftingShadows, lightShafts). cloudDrift: x 1 =
  // the clouds' field broken into heaps of many sizes (CloudField), whose shadows read from every height of the camera; y how
  // much of the sun's light a cloud's shadow takes (0.75 without); z how wide a shadow's soft edge is (in the field's
  // values); w how much darker the sea goes in a cloud's shadow. shaftBand: the low band of air over the ground whose
  // sunlight the shafts' pass works out finely, which the light in the air (air.h) then leaves to it: x the band's top over
  // the ground (0: no band, the light in the air as without it), y how far from the eye it reaches (it fades out over the
  // last fifth), z the haze in it at the ground (share of light lost per world unit), w the haze under the clouds' layer
  // (the same; the rays below breaks in the clouds). shaftGround: x the ground's height unit (Terrain::HeightUnit), y, z the
  // map's width and height, w the water's level (-1e9: none). shaftMore: x the share of the band's haze over open ground (the
  // woods hold all of it); y [seafog] the water's level where the light in the air ends (Air::waterEnds; -1e9: nowhere); z, w
  // [misttone] the strength and the forward scattering of the shafts' pass's light in the band. shaftLow: the low haze under broken clouds (its thickness: shaftBand.w): x the
  // height it thins to 1/e over, y its forward scattering, z how far from the eye the shafts' pass works out its sunlight
  // (finely, through the clouds' shadow at every step; the light in the air leaves it to the pass; 0: the light in the air
  // keeps it: a soft glow), w unused. driftPicture: this frame's picture of the drifting shadows round what the camera
  // sees (Sunlight::Drift, bound at kCloudShadowSlot in the clouds' own picture's place: it holds theirs too), at the
  // clouds' underside: x, y its middle (world x, z); z 1 / its width; w 1 = drawn (before it is, and beyond it, the
  // shadows are worked out from the field where they are read).
  float cloudDrift[4];
  float shaftBand[4];
  float shaftGround[4];
  float shaftMore[4];
  float shaftLow[4];
  float driftPicture[4];
  // (sky) The far sea (World::beyondLand, BeyondLand::SetView; view.h's BeyondSea): seen from above, what lies past the
  // world beyond the edge (past the map's mirrored continuation and between the coasts of the land far off) is the sea and
  // not the horizon's haze: x 1 = on (a map with water, a time of day); y the sea's level; z the haze it is lost in by 1/e
  // (world units), w the height over the sea that haze thins to 1/e over (the land far off's, BeyondLand::haze, hazeHeight).
  float beyondSea[4];
  // [shadowmask] The sun's shadow on the ground worked out once a visible pixel (sun_mask.h, World::shadowMask): x 1 = the
  // ground's pass reads it (lighting.h, SunShadowSeen; 2: and checks it, SunMask::check); y unused; z the mask's words a row;
  // w its rows. 0: as without it.
  float shadowMask[4];
  // [weather] The mist's layer, more (World::lowFog): x how evenly its banks lie where the light in the air reads them for
  // a cell (view.h, MistBanks: 0 as they are, in banks with clear air between; 1 alike everywhere): the low fog's layer
  // lies more evenly than the mist's banks, or from above it showed as dark holes cut in it. 0: as without it.
  // [mistpatch] (World::mistPatches) y how much of the layer lies only in wide patches with clear air between them (view.h,
  // MistPatches): in a thick fog all of it, the morning's mist too; z where the patches' field begins to hold it (0: no
  // patches, as before); w [detail] how strongly a remastered unit's surface gains a fine grain where its textures are
  // magnified (World::unitDetail; 0: none, as before).
  float mistMore[4];
  // [snowshade] The shade on lying snow under an overcast (World::snowShade; lighting.h's ModernLight, terrain.cpp's
  // SnowAround): x how much of it there is (0: none, every surface exactly as without it; 1 under a full overcast, by how
  // overcast the sky is), each surface taking it by how much snow lies on it; y the least share of the sun's light that
  // reaches snow through the clouds (the clouds' own shadow takes no more than the rest of it); z how much brighter the sky's
  // light is on a face turned toward the sun's side than on level snow (and darker on one turned away); w how far the sky's
  // light in the shade leans blue. snowShadeMore: x how much deeper the snow's cut of the sky's light is (the shelter's and the
  // hollows'), y how much a hollow of the ground shades the snow in it, z over how many world units round a place the ground's
  // heights are read for that, w the share of the weak sun's light on open level snow the sky's light there is cut by.
  float snowShade[4];
  float snowShadeMore[4];
  // The ground's drawing, three faults mended (the map scan of 2026-11-11; each 0: as before). x [puddlesun]
  // (World::puddleSunSoft; lighting.h's ModernLight): 1 = the sun's (or the moon's) highlight on still water on the ground (a
  // rain puddle, the water in a rut or in the mud's low places) takes a lobe no sharper than wind and the rain's drops leave
  // it, not the mirror's own. y [matteye] (World::groundMattEye; terrain.cpp, with GROUND_MATT): 1 = dry ground is matt
  // also where the eye skims the ground's slope, not only where the light does. z [layernormals] (World::layerNormalsOwn;
  // terrain.cpp's RICH): 1 = a remastered layer's small shapes are laid by the share its colour is laid with, not by the
  // mask's raw value; 2 [layercut] (World::layersCut) = and a layer that is not there is not read. w [surmatt] (World::surroundMatt with groundMatt; surround.cpp): 1 = the land
  // outside the map is matt at grazing light as the map's dry ground is.
  float groundLook[4];
  // [edgesea] The world beyond the map's edge, more: x over how many world units past the edge the WATER dims
  // (World::surroundEdgeBandWater; lighting.h's BEYOND_BAND in the water's pipelines, water.cpp's EDGE_SEA), where the land
  // dims over beyondLand.y: 0 as the land does
  // (as before); y [farform] how much of its form (its light and shade) the sculpted land far out keeps in the far
  // distance's tone (World::surroundFarForm; lighting.h's BeyondFar; 0: none, as before); z [finemetal] how strongly a unit's
  // metal gains a fine tiling detail of its own close to the camera (World::unitFineMetal; 0: none, as before); w [sloperelief]
  // (World::slopeRelief): 1 = a material's small shapes keep their form on a slope (SlopeUp, below; 0: as before).
  float beyondMore[4];
  // [planet] xyz: what the planet's water colour adds to 1 (PlanetLight::water; 0: our own sea); w unused.
  float planetWater[4];
  // [screenlight] Bounce light from the screen (screen_light.h, World::screenLight): x how much of it a surface takes (0: none,
  // exactly as without it); y, z the size of its picture of the frame before; w [glowlight] above 0: the effects' light too (glow_light.h; the same size and frame), and [glowroom] how bright it makes a surface at most. screenLast: world -> that frame's screen.
  float screenLight[4];
  Mat4 screenLast;
};

// The same block, as HLSL source: shaders start with it.
inline const char kViewShaderBlock[] = R"hlsl(
cbuffer View : register(b0) {
  row_major float4x4 viewProj;
  float3 cameraPosition;
  float time;
  float4 viewport;        // width, height, 1 / width, 1 / height
  float3 sunDirection;    // toward the sun
  float look;             // 0: the original's lighting, 1: the modern one
  float3 sunColor;
  float lightMultiplier;
  float3 sunAmbience;
  float shadowsOn;
  float3 shadowFill;
  float cascadeCount;
  float4 modern;          // x: sun strength, y: sky strength, z: exposure
  row_major float4x4 shadowMatrix[4];
  float4 cascadeTexel;
  float4 lightGrid;       // the small lights' grid: corner x, z; 1 / square size; 1 = there are lights
  float4 lightGridSize;   // squares across, down; the row where the lights begin
  float4 skyZenith;       // the computed sky (sky.h): rgb overhead; w: 1 = computed, 0 = the map's own
  float4 skyHorizon;      // rgb at the horizon; w: how much it is night
  float4 skyGlow;         // rgb around the sun or moon; w: how bright the day is
  float4 skyBody;         // toward the sun; w: 1 = the moon's light falls
  float4 skyMoon;         // toward the moon
  float4 skyClouds;       // the cloud layer: x cover 0..1; y, z its drift (world units); w its change
  float4 weather;         // x wet 0..1; y snow lying 0..1; z the air's thickness per world unit; w the most it hides
  float4 falling;         // x rain 0..1; y snow 0..1; z a lightning's flash; w: the night's dimming of glowing effects (0: none)
  float4 mist;            // the mist on low ground: x thickness per world unit at its floor; y the floor's height; z 1 / its depth; w the most it hides
  float4 inspect;         // x: what lit surfaces show instead of their lit colour (0: nothing special; view.h)
  float4 tracksArea;      // the tracks in lying snow: x, y: 1 / the map's width and height; z: 1 = there are tracks
  float4 beyond;          // the world beyond the map's edge: x, y the map's size; z: 1 / how far out it goes (0: not at all); w: the light kept just outside
  float4 air;             // light in the air (air.h): x 1 = on; y the volume's nearest distance; z log(farthest / nearest); w the most it hides
  float4 cloudShadow;     // the volumetric clouds' shadows (clouds.h): x their underside (0: none); y, z the picture's middle; w 1 / its width
  float4 softShadows;     // x 1 = soft shadows; y an edge's growth per world unit from the caster; z the search for casters, w the widest edge (world units)
  float4 temporal;        // the temporal upscaler: x the textures' level of detail bias (0 without it)
  float4 skyTable;        // the sky from tables: x 1 = ComputedSky reads its view; y the clouds' grey share, z its brightness; w the night's faint light
  float4 skyExtra;        // rgb: lightning's light for a moment; w 1: a cinematic camera (cinecam), the far distance not greyed
  float4 bounce;          // bounce light: x 1 = on; y the columns' spacing; z, w the grid's first column across x and z
  float4 bounceLayers;    // the probes' heights over the ground
  float4 rayEffects;      // reflections by ray tracing: x 1 = on; y how far a ray looks; z, w the map's size
  float4 shore;           // wet shorelines: x 1 = on; y the water's level; z the wet band's height; w the caustics' strength
  float4 leaves;          // light through leaves: x 1 = on; y how much
  float4 smokeShadow;     // smoke's shadow (smoke.h): x 1 = surfaces take it; y the least spread; z the strength; w 1 = the map is drawn
  row_major float4x4 smokeMatrix;  // world -> the smoke's shadow map (z: the height along the light)
  float4 rayLights;       // the small lights' shadows by rays: x 1 = on; y rays a place casts at most; z, w a light's size / radius (a beam's)
  float4 winterWater;     // winter water: x how far the water has gone over to winter (0: not at all); y the water's level; z, w the map's size
  float4 beyondLand;      // (beyondland) the soft edge: x its shadow's width in pixels (0: off); y the dimming's width; z the shadow's darkness; w the colour lost
  float4 cloudDrift;      // [sunlight] drifting cloud shadows: x 1 = on (the broken field); y a shadow's strength; z its edge; w the sea's darkening
  float4 shaftBand;       // [sunlight] light shafts: x the low band's top over the ground (0: none); y its reach from the eye; z its haze; w the haze under the clouds
  float4 shaftGround;     // [sunlight] x the ground's height unit; y, z the map's size; w the water's level
  float4 shaftMore;       // [sunlight] x the share of the band's haze over open ground; y [seafog] the level under which there is no air (-1e9: none)
  float4 shaftLow;        // [sunlight] the low haze: x its height; y its forward scattering; z the shafts' pass's reach for it
  float4 driftPicture;    // [sunlight] the drifting shadows' picture: x, y its middle; z 1 / its width; w 1 = drawn this frame
  float4 beyondSea;       // (sky) the far sea from above: x 1 = on; y the sea's level; z its haze's 1/e distance; w the haze's thinning height
  float4 shadowMask;      // [shadowmask] the sun's shadow mask on the ground: x 1 = the ground reads it; z its words a row; w its rows
  float4 mistMore;        // [weather] the mist's layer, more: x how evenly its banks lie where the light in the air reads them;
                          // [mistpatch] y how much of it lies in patches; z the patches' field's edge (0: none)
  float4 snowShade;       // [snowshade] the shade on lying snow: x how much (0: none); y the sun's least share through the clouds;
                          // z the sky's lean toward the sun's side; w the shade's blue
  float4 snowShadeMore;   // [snowshade] x the snow's cut of the sky deeper; y the hollows' shade; z the reach they are read over;
                          // w the share of the weak sun's light the sky's light is cut by
  float4 groundLook;      // x [puddlesun] 1 = the sun's highlight on still ground water soft; y [matteye] 1 = dry ground matt
                          // where the eye skims it too; z [layernormals] 1 = a remastered layer's shapes laid as its colour;
                          // w [surmatt] 1 = the land outside the map matt at grazing light too
  float4 beyondMore;      // [edgesea] x over how many world units past the map's edge the water dims (0: as the land, beyondLand.y);
                          // y [farform] how much of its form the sculpted land far out keeps in the far distance's tone;
                          // z [finemetal] the fine metal detail's strength (0: none); w [sloperelief] 1 = small shapes keep their form on a slope
  float4 planetWater;     // [planet] xyz: the water's own colour times 1 + this (the sky it mirrors: PlanetMirror); w: the sun's mirror image held under this (0: not)
  float4 screenLight;     // [screenlight] bounce light from the screen: x how much (0: none); y, z its picture's size; w [glowlight] the effects' light: how bright at most (0: none)
  row_major float4x4 screenLast;
};
// [sloperelief] The ground's materials are read lying flat; their normals are then turned with the ground (the turn that takes "up" to
// the ground's normal `base`; the ground, the land outside, snow, mud, the pads). The turn's middle row was written as `base` itself, whose
// x and z want the other sign: a shape leaning across the slope came out right, one leaning up or down it lost its lean, by half at 20
// degrees and all of it at 45. SlopeUp is that row: right with World::slopeRelief, else as it was.
float3 SlopeUp(float3 base) { return beyondMore.w > 0.5 ? float3(-base.x, base.y, -base.z) : base; }
// (every texture read with Sample takes the temporal upscaler's bias: textures with levels - the art's - are
// read as finely as the screen's size wants; pictures drawn by the renderer have one level and do not change)
#define Sample(s, uv) SampleBias(s, uv, temporal.x)
SamplerState samplerAniso : register(s0);        // anisotropic, wrap
SamplerState samplerLinearClamp : register(s1);
SamplerState samplerPointClamp : register(s2);
SamplerState samplerLinear : register(s3);       // trilinear, wrap
SamplerState samplerPoint : register(s4);        // point, wrap
SamplerComparisonState samplerShadow : register(s5);

// The sky from tables (sky.h, Sky::BuildTables): its view from the eye, three slices (the smooth part; the haze's
// light for the sun and for the moon, whose glow round the body is taken per pixel). Where a direction lies in
// it (round from +x; from overhead through the horizon, at the middle, to straight down, as Hillaire maps it
// for an eye 500 m up), and the haze's glow round a body.
Texture3D skyViewTable : register(t32);
float2 SkyTableUv(float3 d) {
  const float r = 6360e3 + 500, rho = sqrt(500.0 * (2 * 6360e3 + 500.0));
  float beta = acos(rho / r), horizon = 3.14159265 - beta;
  float zenith = acos(clamp(d.y, -1, 1));
  float v = zenith < horizon ? 0.5 * (1 - sqrt(saturate(1 - zenith / horizon))) : 0.5 + 0.5 * sqrt(saturate((zenith - horizon) / beta));
  return float2(atan2(d.z, d.x) / (2 * 3.14159265), 0.5 / 108 + v * (1 - 1.0 / 108));
}
float SkyHazeGlow(float mu) {
  const float g = 0.76;
  mu = clamp(mu, -1, 1);
  return 3.0 / (8.0 * 3.14159265) * ((1 - g * g) * (1 + mu * mu)) / ((2 + g * g) * pow(1 + g * g - 2 * g * mu, 1.5));
}
// The air's light from a direction as the table has it (no clouds, no night glow: the sky's pass adds its own).
// (made unit length here: a mirrored direction from a normal a little longer than 1 gave the haze's glow a cosine
// above 1 and a power of a negative number, black pixels along the rocks' ridges)
float3 SkyFromTable(float3 d) {
  d *= rsqrt(max(dot(d, d), 1e-12));
  float2 uv = SkyTableUv(d);
  return skyViewTable.SampleLevel(samplerLinear, float3(uv, 0.5 / 3), 0).rgb +
         skyViewTable.SampleLevel(samplerLinear, float3(uv, 1.5 / 3), 0).rgb * SkyHazeGlow(dot(d, skyBody.xyz)) +
         skyViewTable.SampleLevel(samplerLinear, float3(uv, 2.5 / 3), 0).rgb * SkyHazeGlow(dot(d, skyMoon.xyz));
}

// Bounce light (bounce.h): 32 x 32 columns of probes from column (bounce.z, bounce.w) on, `bounce.y` apart, four
// probes in each at bounceLayers over the ground (bounceColumns: its height, by the column's number mod 32, as the
// probes' places in the pictures are). Each probe's light from every side (octahedral, 6 x 6 with a border) and
// how far it sees (the mean distance and its square, 14 x 14 with a border).
Texture2D effectsLightPicture : register(t48);  // [glowlight]
Texture2D bounceLight : register(t34);
Texture2D bounceSight : register(t35);
Texture2D<float> bounceColumns : register(t36);
float2 BounceOct(float3 n) {  // a direction to the octahedral square's -1..1 (y up)
  n /= abs(n.x) + abs(n.y) + abs(n.z);
  float2 o = n.xz;
  if (n.y < 0) o = (1 - abs(o.yx)) * float2(o.x >= 0 ? 1 : -1, o.y >= 0 ? 1 : -1);
  return o;
}
float3 BounceDir(float2 o) {  // and back
  float3 n = float3(o.x, 1 - abs(o.x) - abs(o.y), o.y);
  if (n.y < 0) n.xz = (1 - abs(n.zx)) * float2(n.x >= 0 ? 1 : -1, n.z >= 0 ? 1 : -1);
  return normalize(n);
}
int2 BounceTile(int2 column) { return ((column % 32) + 32) % 32; }
float BounceBase(int2 column) { return bounceColumns.Load(int3(BounceTile(column), 0)); }
float3 BounceProbe(int2 column, int layer) {
  return float3(column.x * bounce.y, BounceBase(column) + bounceLayers[layer], column.y * bounce.y);
}
float4 BounceLightOf(int2 column, int layer, float3 n) {  // (a: 1, or 0 for a probe inside something)
  int2 tile = BounceTile(column) + int2(0, layer * 32);
  return bounceLight.SampleLevel(samplerLinearClamp, (tile * 8 + 1 + (BounceOct(n) * 0.5 + 0.5) * 6) / float2(256, 1024), 0);
}
float2 BounceSightOf(int2 column, int layer, float3 d) {
  int2 tile = BounceTile(column) + int2(0, layer * 32);
  return bounceSight.SampleLevel(samplerLinearClamp, (tile * 16 + 1 + (BounceOct(d) * 0.5 + 0.5) * 14) / float2(512, 2048), 0).rg;
}
// [screenlight] What the screen of the frame before threw onto the place P (screen_light.h; bound in the probes' place): the
// four of its pixels round where P was seen, those that saw this place and not something before or behind it.
float3 FromLastScreen(Texture2D picture, float3 P) {
  float4 clip = mul(screenLast, float4(P, 1));
  if (clip.w < 1e-4) return 0;
  float2 at = (clip.xy / clip.w * float2(0.5, -0.5) + 0.5) * screenLight.yz - 0.25;  // (each place stands for the upper left of its four pixels)
  if (any(at < -1) || any(at > screenLight.yz)) return 0;
  int2 b = int2(floor(at));
  float2 f = at - b;
  float4 sum = 0;
  [unroll] for (int k = 0; k < 4; ++k) {
    int2 o = int2(k & 1, k >> 1);
    float4 v = picture.Load(int3(clamp(b + o, 0, int2(screenLight.yz) - 1), 0));
    float w = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 0.01;
    sum += float4(v.rgb, 1) * (v.a > 0 && abs(v.a - clip.w) < 0.1 + clip.w * 0.02 ? w : 0);
  }
  return sum.a > 0 ? sum.rgb / sum.a : 0;
}
float3 ScreenLightAt(float3 P) { return FromLastScreen(bounceLight, P); }
// [glowlight] The effects' light likewise. It changes slowly from place to place, so a pixel that saw something a little before or
// behind counts as well, less the further off it is: blades of grass and leaves that moved since would otherwise be left dark.
float3 EffectsLightAt(float3 P) {
  float4 clip = mul(screenLast, float4(P, 1));
  if (clip.w < 1e-4) return 0;
  float2 at = (clip.xy / clip.w * float2(0.5, -0.5) + 0.5) * screenLight.yz - 0.25;
  if (any(at < -1) || any(at > screenLight.yz)) return 0;
  int2 b = int2(floor(at));
  float2 f = at - b;
  float4 sum = 0;
  float fits = 0;
  [unroll] for (int k = 0; k < 4; ++k) {
    int2 o = int2(k & 1, k >> 1);
    float4 v = effectsLightPicture.Load(int3(clamp(b + o, 0, int2(screenLight.yz) - 1), 0));
    float w = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 0.01, off = (v.a - clip.w) / (1 + clip.w * 0.02);
    sum += float4(v.rgb, 1) * (v.a > 0 ? w / (1 + off * off) : 0);
    if (v.a > 0) fits = max(fits, 1 / (1 + off * off));
  }
  return sum.a > 0 ? sum.rgb / sum.a * saturate(fits * 4) : 0;  // (none of them near it in depth: something else stood there)
}
// The light coming in at P (facing N) from round about, as the eight probes round it have it (each by how near it
// is, how much it faces the place, and whether it sees it); `inside`: 1 well within the grid, fading to 0 over its
// outer columns.
float3 BounceAt(float3 P, float3 N, out float inside) {
  float2 g = P.xz / bounce.y - bounce.zw;
  inside = saturate(min(min(g.x, g.y), min(31 - g.x, 31 - g.y)) * 0.5);
  if (inside <= 0) return 0;
  int2 i0 = int2(clamp(floor(g), 0, 30));
  float2 f = saturate(g - i0);
  int2 c0 = i0 + int2(bounce.zw);
  float base = lerp(lerp(BounceBase(c0), BounceBase(c0 + int2(1, 0)), f.x), lerp(BounceBase(c0 + int2(0, 1)), BounceBase(c0 + int2(1, 1)), f.x), f.y);
  float h = P.y - base;
  int k = h < bounceLayers.y ? 0 : h < bounceLayers.z ? 1 : 2;
  float t = saturate((h - bounceLayers[k]) / (bounceLayers[k + 1] - bounceLayers[k]));
  float3 biased = P + N * 0.3;
  float3 sum = 0;
  float weights = 0;
  [unroll] for (int i = 0; i < 8; ++i) {
    int2 o = int2(i & 1, (i >> 1) & 1);
    int up = i >> 2, layer = k + up;
    int2 column = c0 + o;
    float3 toProbe = BounceProbe(column, layer) - biased;
    float distance = length(toProbe);
    float3 dir = toProbe / max(distance, 1e-4);
    float w = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) * (up ? t : 1 - t);
    float facing = (dot(dir, N) + 1) * 0.5;
    w *= facing * facing + 0.2;
    float2 seen = BounceSightOf(column, layer, -dir);
    if (distance > seen.x) {  // (the probe sees something nearer that way: Chebyshev's bound on how likely it sees the place)
      float variance = abs(seen.y - seen.x * seen.x), d = distance - seen.x;
      float chance = variance / (variance + d * d);
      w *= max(chance * chance * chance, 0.05);
    }
    float4 light = BounceLightOf(column, layer, N);
    w = max(w, 1e-6) * lerp(0.02, 1, light.a);  // (a probe inside something all but passed over)
    sum += light.rgb * w;
    weights += w;
  }
  return sum / weights;
}

// [watersun] The falling light on water, its foam and spray (linear). By the hour (the computed sky) it is the sun's own. By a
// map's own light it has the colour that light has on white ground in the original: what the sun's colour lacks of 1, the
// map's fill light fills (OriginalLight, lighting.h), as bright as the sun's alone. Without it a map with a yellow sun and
// a blue fill (X1CA_003: snow nearly white) has lemon yellow foam and glare.
float3 SunOnWater() {
  float3 plain = pow(max(sunColor, 0), 2.2) * (lightMultiplier * modern.x);
  if (skyZenith.w > 0.5 || all(sunColor >= 1)) return plain;
  float3 filled = pow(max(sunColor * lightMultiplier + saturate(1 - sunColor) * shadowFill, 1e-4), 2.2);
  const float3 bright = float3(0.2126, 0.7152, 0.0722);
  return filled * (dot(plain, bright) / dot(filled, bright));
}

// [planet] what a planet's water does to the sky it mirrors: as bright or dark as its own colour, with a little of its hue
float3 PlanetMirror() { return 1 + lerp(dot(planetWater.rgb, 1.0 / 3).xxx, planetWater.rgb, 0.4); }

// The computed sky's light from a direction (without the sun's and the moon's own disc). With the sky from
// tables: the table's, greyed by the clouds and lit by the night's faint light and lightning as the fit is.
float3 ComputedSky(float3 d) {
  [branch] if (skyTable.x > 0.5) {
    float3 t = SkyFromTable(d) + float3(0.012, 0.016, 0.028) * skyTable.w;
    t = lerp(t, float3(0.92, 0.96, 1.0) * skyTable.z, skyTable.y) + skyExtra.rgb;
    return lerp(t, skyHorizon.rgb * 0.3, saturate(-d.y * 5));  // below the horizon: the ground far away
  }
  float3 c = lerp(skyHorizon.rgb, skyZenith.rgb, pow(saturate(d.y), 0.5));
  float3 body = skyBody.w > 1.5 ? skyMoon.xyz : skyBody.xyz;  // (the glow's body: SkyLight::glowMoon)
  float s = saturate(dot(d, body));
  float s2 = s * s, s4 = s2 * s2, s16 = s4 * s4 * s4 * s4;
  c += skyGlow.rgb * ((s4 * s * 0.25 + s16 * s16 * s16 * 0.6) * lerp(1, 0.35, saturate(d.y)));
  return lerp(c, skyHorizon.rgb * 0.3, saturate(-d.y * 5));  // below the horizon: the ground far away
}
// The cloud layer (sky.h), 150 above the ground's zero: the layered noise it is cut from at a place
// on the layer (world x, z), how much cloud that makes there, and what of the falling light comes
// through to a place on the ground.
float CloudHash(float3 p) {
  p = frac(p * 0.3183099 + 0.1);
  p *= 17.0;
  return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float CloudNoise(float3 p) {
  float3 cell = floor(p), f = frac(p);
  f = f * f * (3 - 2 * f);
  return lerp(lerp(lerp(CloudHash(cell), CloudHash(cell + float3(1, 0, 0)), f.x), lerp(CloudHash(cell + float3(0, 1, 0)), CloudHash(cell + float3(1, 1, 0)), f.x), f.y),
              lerp(lerp(CloudHash(cell + float3(0, 0, 1)), CloudHash(cell + float3(1, 0, 1)), f.x), lerp(CloudHash(cell + float3(0, 1, 1)), CloudHash(cell + float3(1, 1, 1)), f.x), f.y),
              f.z);
}
float CloudField(float2 q) {
  float3 p = float3((q + skyClouds.yz) * 0.004, skyClouds.w);
  return CloudNoise(p) * 0.55 + CloudNoise(p * 2.3 + 7.1) * 0.3 + CloudNoise(p * 5.1 + 3.3) * 0.15;
}
// [sunlight] (drifting cloud shadows, sunlight.h; view's cloudDrift.x) The same field broken into heaps of many sizes: wide
// patches of weather the heaps gather in (some 550 units), the heaps themselves (some 120), smaller ones (some 50) and their
// ragged edges (some 20), each turned from the last so that no grid shows; the weights sum to 1 as the field's own do.
// They change slowly as they drift (the finer not much faster than the coarse: heaps that drift, not boil). Its own
// function, taken by a branch at the top of each user (CloudShadow, the sky's layer, the volumetric clouds' cover), so
// that without it CloudField is worked out exactly as before.
float CloudFieldBroken(float2 q) {
  float2 p = (q + skyClouds.yz) * 0.004;
  float t = skyClouds.w;
  float2 turned = float2(p.x * 0.8 - p.y * 0.6, p.x * 0.6 + p.y * 0.8);
  float2 again = float2(p.x * 0.28 + p.y * 0.96, p.y * 0.28 - p.x * 0.96);
  return CloudNoise(float3(p * 0.45 + 17.3, t * 0.45 + 17.3)) * 0.28 + CloudNoise(float3(turned * 2.1 + 7.1, t + 7.1)) * 0.4 +
         CloudNoise(float3(again * 4.7 + 3.3, t * 1.2 + 3.3)) * 0.2 + CloudNoise(float3(turned.yx * 11.3 + 1.7, t * 1.5 + 1.7)) * 0.12;
}
float CloudFrom(float field) { return saturate((field - lerp(0.75, 0.2, skyClouds.x)) * 5); }
// [sunlight] How much of a place on the clouds' underside lies under a heap (0..1, soft over cloudDrift.z of the broken
// field either side of the value that leaves the cover's share of the ground in shadow).
// ([cloudmix2] Chris, 2026-11-09: with the clouds' Mixed layout - cloudDrift.x above 1 - the field raised in some wide patches
// and lowered in others, as the volumetric clouds' cover is (clouds.cpp, Coverage): the shadows come in groups with clear
// ground between, in a fair sky too)
float DriftHeaps(float2 q) {
  float field = CloudFieldBroken(q);
  float mixed = saturate(cloudDrift.x - 1);
  [branch] if (mixed > 0) {
    float2 pp = (q + skyClouds.yz) * 0.0013;
    field += (CloudNoise(float3(pp * 1.3 + 31.7, skyClouds.w * 0.2 + 11.3)) - 0.5) * 0.3 * mixed;
  }
  return smoothstep(-cloudDrift.z, cloudDrift.z, field - lerp(0.63, 0.37, skyClouds.x));
}
Texture2D<float> cloudShadowPicture : register(t31);  // (clouds.h: what comes through the clouds toward the sun, at their underside)
// (the clouds' share of the light at the place `q` of their layer: CloudShadow's, and CloudOver's)
float CloudShadowAt(float2 q) {
  if (skyZenith.w < 0.5 || skyClouds.x <= 0) return 1;
  // [sunlight] (drifting cloud shadows, sunlight.h) their own strength and their own soft edge: from this frame's picture
  // of them (Sunlight::Drift, at kCloudShadowSlot: with the volumetric clouds their own shadows in it too) where it
  // reaches; before it is drawn, and beyond it, from the field (soft over cloudDrift.z of it either side of the value that
  // leaves the cover's share of the ground in shadow)
  [branch] if (cloudDrift.x > 0.5) {
    float2 drift = (q - driftPicture.xy) * driftPicture.z + 0.5;
    [branch] if (driftPicture.w > 0.5 && all(drift > 0.001) && all(drift < 0.999))
      return 1 - cloudDrift.y * (1 - cloudShadowPicture.SampleLevel(samplerLinearClamp, drift, 0));
    return 1 - cloudDrift.y * DriftHeaps(q);
  }
  [branch] if (cloudShadow.x > 0) {  // the volumetric clouds' own (their light through them)
    float2 at = (q - cloudShadow.yz) * cloudShadow.w + 0.5;
    if (any(at < 0) || any(at > 1)) return 1;
    return 0.25 + 0.75 * cloudShadowPicture.SampleLevel(samplerLinearClamp, at, 0);
  }
  return 1 - 0.75 * CloudFrom(CloudField(q));
}
float CloudShadow(float3 world) {
  float under = shaftLow.w > 0 ? shaftLow.w : cloudShadow.x > 0 ? cloudShadow.x : 150;  // ([cloudcast] shaftLow.w: Sunlight::Look::cast)
  return CloudShadowAt(world.xz + sunDirection.xz * ((under - world.y) / max(sunDirection.y, 0.2)));
}
// [rainover] How open the sky is straight above a place (1: open, as CloudShadow's): the clouds' layer read where it
// stands over the place, not where the sun's or the moon's light comes through it. What falls from a cloud falls
// under the cloud; its shadow lies hundreds of units off with a low sun, and elsewhere again when the moon takes over.
float CloudOver(float3 world) { return CloudShadowAt(world.xz); }
// The map's pictures (masks, normals, the water's depth) read beyond the map's edge: the map laid
// out again mirrored, so that land and sea go on without a seam. Inside the map: as it is.
float2 MirrorUv(float2 uv) { return 1 - abs(1 - frac(uv * 0.5) * 2); }
// How far outside the map a place is, in world units (0: on the map).
float OutsideMap(float3 world) {
  if (beyond.z <= 0) return 0;
  return length(max(max(-world.xz, world.xz - beyond.xy), 0));
}
// The colour of thick air, and a colour seen through `distance` of it.
// (the light that reaches the ground from the sky, greyed: thick air is lit like the ground under
// it, and is not as bright or as coloured as the sky at the horizon, or a dawn's fog would be orange)
float3 AirColor() {
  float3 light = skyZenith.rgb * 0.85 + skyHorizon.rgb * 0.15;
  return lerp(light, dot(light, float3(0.3, 0.6, 0.1)), 0.7) * 0.65;
}
float3 ThroughAir(float3 color, float distance) {
  if (weather.z <= 0) return color;
  return lerp(color, AirColor(), min(1 - exp(-distance * weather.z), weather.w));
}
// The mist that lies on low ground: how much of what is at `world` it hides from the eye. It is
// thickest at its floor and thins upward; what is lost on the way from the eye is that thickness
// summed along the line of sight (so a valley seen from high above shows as a pool of it, and a
// hilltop stands clear). It lies in banks that drift.
float3 MistColor() { return AirColor() * 0.75; }
// The mist's banks at a place: how thick they are there (0 between them .. 1.5), three sizes of drifting noise (some 125,
// 48 and 17 world units). [weather] `footprint`: how wide a place it is read for (world units; 0 a point). A size of noise
// much smaller than the place read is taken at its mean, eased out from a quarter of its size up to three fifths: the
// light in the air reads them once a cell of its volume (some 24 pixels at 4K, 9 world units from the strategic zoom),
// and the smallest, read at a single point of each cell and blended between cells, showed as a pattern of blocks (Chris's
// snapshot test, 2026-10-25: "pixelated clouds" over the sea in the morning's mist). Read for a point: as before.
// [mistpatch] (World::mistPatches; Chris's second test, 2026-11-04: "Fog has gotten better but its still too grey it should be
// more like a mist like not every single inch of the map needs it") Where the low fog lies: wide patches (two sizes of slow
// noise, some 250 and 110 world units, drifting a twentieth as fast as the clouds), clear air between them: 1 inside a
// patch, 0 between, soft over some tens of units at its edge. Its field's edge at mistMore.z: at 0.5 some two fifths of the
// ground lie in a patch and half of it wholly clear (counted on the noise). Before, the low fog's banks were evened to at
// least 0.64 of the layer everywhere (mistMore.x): no place on the map was clear of it. Wide against a cell of the light in
// the air's volume (some 24 world units at most), so read at a point.
static const float2x2 kMistTurn = float2x2(0.84, 0.5426, -0.5426, 0.84);  // [mistgrid] some 33 degrees (the other way round: mul(q, it))
static const float2x2 kMistTurn2 = float2x2(0.2588, 0.9659, -0.9659, 0.2588);  // (75 degrees)
float MistPatches(float2 xz) {
  float2 q = xz + skyClouds.yz * 0.05;
  // ([mistgrid] as the banks below: each size turned, so that no squares along the map's sides show from far up)
  float n = CloudNoise(float3(mul(kMistTurn, q) * 0.004 + 31.7, skyClouds.w * 0.8 + 21.0)) * 0.7 + CloudNoise(float3(mul(q, kMistTurn) * 0.009 + 13.1, skyClouds.w * 1.3 + 4.0)) * 0.3;
  return smoothstep(mistMore.z - 0.07, mistMore.z + 0.07, n);
}
float MistBanks(float2 xz, float footprint) {
  // [mistpatch] (that share of the layer in its patches alone, the rest as it was; none: 1)
  float patches = mistMore.z > 0 ? lerp(1, MistPatches(xz), mistMore.y) : 1;
  float2 q = xz + skyClouds.yz * 0.12;
  // ([mistgrid] one noise along the map's sides showed as squares over the whole map's sea at sunrise: the widest banks are
  // two, turned each its own way, spread about their mean as one is)
  float n0 = saturate(0.5 + (CloudNoise(float3(mul(kMistTurn, q) * 0.0068, skyClouds.w * 2.5 + 11.0)) + CloudNoise(float3(mul(q, kMistTurn) * 0.0103 + 17.9, skyClouds.w * 2.5 + 15.0)) - 1) * 0.7071);
  [branch] if (footprint <= 0) {  // (a point: exactly as before)
    return smoothstep(0.28, 0.8, n0 * 0.5 + CloudNoise(float3(mul(kMistTurn2, q) * 0.021 + 7.3, skyClouds.w * 4.0 + 3.0)) * 0.3 +
                                 CloudNoise(float3(mul(kMistTurn, q) * 0.057 + 2.9, skyClouds.w * 6.0 + 5.0)) * 0.2) * 1.5 * patches;
  }
  float3 keep = 1 - smoothstep(0.25, 0.6, footprint * float3(1.0 / 125, 1.0 / 47.6, 1.0 / 17.5));
  float n1 = keep.y > 0 ? CloudNoise(float3(mul(kMistTurn2, q) * 0.021 + 7.3, skyClouds.w * 4.0 + 3.0)) : 0.5;
  float n2 = keep.z > 0 ? CloudNoise(float3(mul(kMistTurn, q) * 0.057 + 2.9, skyClouds.w * 6.0 + 5.0)) : 0.5;
  float banks = smoothstep(0.28, 0.8, lerp(0.5, n0, keep.x) * 0.5 + lerp(0.5, n1, keep.y) * 0.3 + lerp(0.5, n2, keep.z) * 0.2) * 1.5;
  return lerp(banks, 1, mistMore.x) * patches;  // (the low fog's: more even; [mistpatch] and in its patches)
}
// [weather] How wide a cell of the light in the air's volume is, `away` world units from the eye (its `cellsAcross` across
// the picture): for MistBanks.
float AirCellWidth(float away, float cellsAcross) { return away * 2 / max(length(viewProj[0].xyz), 1e-6) / max(cellsAcross, 1); }
float MistLost(float3 world) {
  if (mist.x <= 0) return 0;
  float a = max((cameraPosition.y - mist.y) * mist.z, -1), b = max((world.y - mist.y) * mist.z, -1);
  float d = a - b;
  float mean = abs(d) > 1e-3 ? (exp(-b) - exp(-a)) / d : exp(-a);
  float banks = MistBanks(world.xz, 0);
  return min(1 - exp(-length(world - cameraPosition) * mist.x * mean * banks), mist.w);
}
// Light in the air (air.h), when it is on: what the air between the eye and `world` adds to what is
// seen there (rgb) and what of the light from there still comes through (a). The volume holds, for
// each cell, the sum from the eye to the cell's far end, its depth spaced by the log of the distance;
// (airfix) the cell its column meets the ground in ends there, and its last layer says where (air.cpp, Sum).
Texture3D airVolume : register(t30);
// (airfix) The volume's layers past its cells: where each column meets the ground (x, and y / 1024: a share of the volume's
// depth by the log of the distance; 2: never), then the column's sums at places before where it meets the ground, from
// kAirPast steps past it to kAirAhead steps before it, a step a kAirAhead-th of a cell's length there (air.cpp, Sum).
static const int kAirAhead = 6, kAirPast = 2;
static const int kAirLayers = 2 + kAirAhead + kAirPast;  // (all past the cells)
// The air's thickness along a line of sight: the mist thickest at its floor and thinning upward (`mistHere` its thickness at
// the floor; summed as MistLost sums it), the rest alike all along (`rest`, per world unit). Its heights over the mist's floor
// in the mist's depths at `t` world units from the eye (`y0` the eye's height, `rayY` how much it climbs a unit), held below
// its floor as the gather holds them:
float AirMistHeight(float t, float y0, float rayY) { return max((y0 + rayY * t - mist.y) * mist.z, -1); }
// and from t0 to t1, from those (`u0`, `e0` = exp(-u0); `u1`, `e1`).
float AirStretch(float t0, float t1, float u0, float e0, float u1, float e1, float mistHere, float rest) {
  float mean = abs(u1 - u0) > 1e-3 ? (e0 - e1) / (u1 - u0) : e0;
  return (mistHere * mean + rest) * max(t1 - t0, 0);
}
// How far through the air of a stretch from `begins` to `ends` a place `t` lies (0..1), by how its thickness is spread.
float AirShareOf(float t, float begins, float ends, float y0, float rayY, float mistHere, float rest) {
  float upto = clamp(t, begins, ends);
  [branch] if (mistHere > 0) {
    float u0 = AirMistHeight(begins, y0, rayY), u1 = AirMistHeight(upto, y0, rayY), u2 = AirMistHeight(ends, y0, rayY);
    float e0 = exp(-u0), e1 = exp(-u1), e2 = exp(-u2);
    float done = AirStretch(begins, upto, u0, e0, u1, e1, mistHere, rest);
    float whole = done + AirStretch(upto, ends, u1, e1, u2, e2, mistHere, rest);
    return whole > 1e-9 ? saturate(done / whole) : 1;
  }
  return ends > begins ? (upto - begins) / (ends - begins) : 1;
}
// Between the sums at a stretch's near end and its far end, a place `share` of the way through its air (the light it throws
// and what it takes, both as its own light falls off through it).
float4 AirBetween(float4 from, float4 into, float share) {
  float kept = saturate(into.a / max(from.a, 1e-6));
  float lost = kept > 0.8 ? (1 - kept) * (1 + 0.5 * (1 - kept)) : -log(max(kept, 1e-6));
  float w = share * (1 + 0.5 * lost * (1 - share));  // (thin: near enough, without the exponentials)
  [branch] if (lost > 0.2) w = (1 - exp(-lost * share)) / (1 - exp(-lost));
  return lerp(from, into, w);
}
// [weather] The volume read across the picture by a cubic B-spline over the four by four columns round the place (in four
// filtered reads, each weighted between two columns as the spline's weights split), along its depth as before. Read
// straight between the columns, the light in the air changed its slope at every column, and the mist and fog seen from
// far up showed the cells as soft blocks (some 24 pixels at 4K; Chris's "pixelated clouds", 2026-10-25). Not for the
// air's own haze alone (`smooth` off: clear air, as before), where nothing changes fast across the picture; only in the
// passes that ask for it (AIR_SMOOTH: the ground's and the water's).
// [airedge] `smooth` 0..1: how much of the spline; beside a ridge's edge none of it (AirAt).
float4 AirVolumeRead(float2 uv, float layer, float2 cells, float smooth) {
  float4 plain = 0;
  [branch] if (smooth < 1) {
    plain = airVolume.SampleLevel(samplerLinearClamp, float3(uv, layer), 0);
    if (smooth <= 0) return plain;
  }
  float2 x = uv * cells - 0.5, i = floor(x), f = x - i;
  float2 f2 = f * f, f3 = f2 * f;
  float2 w0 = (1 - 3 * f + 3 * f2 - f3) / 6, w1 = (4 - 6 * f2 + 3 * f3) / 6, w2 = (1 + 3 * f + 3 * f2 - 3 * f3) / 6, w3 = f3 / 6;
  float2 g0 = w0 + w1, g1 = w2 + w3;
  float2 p0 = (i - 0.5 + w1 / g0) / cells, p1 = (i + 1.5 + w3 / g1) / cells;
  float4 spline = g0.y * (g0.x * airVolume.SampleLevel(samplerLinearClamp, float3(p0.x, p0.y, layer), 0) +
                 g1.x * airVolume.SampleLevel(samplerLinearClamp, float3(p1.x, p0.y, layer), 0)) +
         g1.y * (g0.x * airVolume.SampleLevel(samplerLinearClamp, float3(p0.x, p1.y, layer), 0) +
                 g1.x * airVolume.SampleLevel(samplerLinearClamp, float3(p1.x, p1.y, layer), 0));
  return smooth < 1 ? lerp(plain, spline, smooth) : spline;
}
static const float AIR_EDGE = 0.015;  // [airedge] how far off one plane (a share of the way to the eye) the columns' ground may lie and still be smoothed over
float4 AirAt(float3 world) {
  // [seafog] There is no air under the water: what lies in it is seen through the air as far as the surface. The volume's cells past
  // where a column meets the water hold air again (for what is seen past a ridge), so the bed took fog from under the sea, more or
  // less of it by which cell the surface lay in: circles round the point under the eye, one to a cell (Chris's film of 2026-12-29).
  [flatten] if (world.y < shaftMore.y && cameraPosition.y > shaftMore.y)
    world = lerp(cameraPosition, world, (cameraPosition.y - shaftMore.y) / (cameraPosition.y - world.y));
  float4 clip = mul(viewProj, float4(world, 1));
  float2 uv = clip.w > 1e-4 ? saturate(clip.xy / clip.w * float2(0.5, -0.5) + 0.5) : float2(0.5, 0.5);
  uint cellsX, cellsY, layers;
  airVolume.GetDimensions(cellsX, cellsY, layers);
  // (airfix) Near the ground, from the columns' sums at places as far before where each meets the ground as this place lies
  // before the ground between them (read at the same distance, the nearer columns' sums end short of it at their own ground:
  // lines and stripes where the columns met the ground in different cells); away from it, from the cell it lies in, how far
  // through it by how the air is spread over it (AirShareOf), not by its share of the distance (a thin layer of mist in a
  // long cell showed as rings of fog round the eye, one to a cell).
  int cellsZ = int(layers) - kAirLayers;
  float step = air.z / cellsZ, growth = exp(step);
  float away = length(world - cameraPosition), rayY = (world.y - cameraPosition.y) / max(away, 1e-4);
  // where the four columns round the place meet the ground (in full: the card filters half floats to their own precision)
  float2 across = uv * float2(cellsX, cellsY) - 0.5, f = frac(across);
  int2 corner = int2(floor(across)), last = int2(cellsX, cellsY) - 1;
  float4 ground, weight;
  [unroll] for (int c = 0; c < 4; ++c) {
    int2 o = int2(c & 1, c >> 1);
    float2 meets = airVolume.Load(int4(clamp(corner + o, 0, last), cellsZ, 0)).xy;
    ground[c] = air.y * exp((meets.x + meets.y / 1024) * air.z);
    weight[c] = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y);
  }
  float lo = min(min(ground.x, ground.y), min(ground.z, ground.w)), hi = max(max(ground.x, ground.y), max(ground.z, ground.w));
  float mid = dot(ground, weight);
  float ahead = (mid - away) / (mid * (1 - 1 / growth)) * kAirAhead;  // (how far before the ground, in the steps of its layers)
  // (by the ground's layers: fully within them, fading out over their last step either end, not across an edge where the
  // columns meet the ground far apart)
  float byGround = saturate(kAirAhead - ahead) * saturate(ahead + kAirPast) * saturate(2 - (hi - lo) / max(0.125 * away, 1e-3));
  float4 a = 0;
  // ([weather] the ground's and the water's passes, AIR_SMOOTH, with mist, fog or rain's or snow's murk: AirVolumeRead. Not the
  // models': the blocks showed on the wide ground and sea, and the trees' many layers made it dear, 3 ms of the card at 4K)
#ifdef AIR_SMOOTH
  float smooth = mist.x > 0 || weather.z > 1e-4 ? 1 : 0;
  // [airedge] (the spline's outer columns, seen at its four corners: where one looks past a ridge's edge, down to ground far
  // behind, its mist came into the picture as a bright stepped line some columns inside the ridge)
  [branch] if (smooth > 0) {
    // (on one plane, however steeply looked along, one over the distance changes evenly across the picture: two corners
    // across from each other and the four in the middle have the same mean)
    float4 out_;
    [unroll] for (int k = 0; k < 4; ++k) {
      float2 meets = airVolume.Load(int4(clamp(corner + int2(k & 1 ? 2 : -1, k >> 1 ? 2 : -1), 0, last), cellsZ, 0)).xy;
      out_[k] = exp(-(meets.x + meets.y / 1024) * air.z) / air.y;
    }
    float inner = dot(1 / ground, 0.25), off = max(abs((out_.x + out_.w) * 0.5 - inner), abs((out_.y + out_.z) * 0.5 - inner)) * away;
    smooth = saturate(2 - off / AIR_EDGE);
  }
#else
  const float smooth = 0;
#endif
  [branch] if (byGround < 1) {
    // (the mist's banks only matter beside the weather's haze: alone, its spread is the same in them as between them)
    float mistHere = mist.x;
    [branch] if (mistHere > 0 && weather.z > 0) mistHere *= MistBanks(world.xz, AirCellWidth(away, cellsX));  // ([weather] as the volume read them)
    int k = min(int(log(max(away, air.y) / air.y) / step), cellsZ - 1);
    float end = air.y * exp((k + 1) * step), start = k > 0 ? end / growth : 0;
    float4 from = k > 0 ? AirVolumeRead(uv, (k - 0.5) / layers, float2(cellsX, cellsY), smooth) : float4(0, 0, 0, 1);
    float4 into = AirVolumeRead(uv, (k + 0.5) / layers, float2(cellsX, cellsY), smooth);
    float ends = mid >= start ? min(end, max(mid, away)) : end;  // (the cell ends at the ground where it meets it)
    a = AirBetween(from, into, AirShareOf(away, start, ends, cameraPosition.y, rayY, mistHere, weather.z + 1.5e-4)) * (1 - byGround);
  }
  [branch] if (byGround > 0)
    a += AirVolumeRead(uv, (cellsZ + 1 + kAirPast + clamp(ahead, -kAirPast, kAirAhead) + 0.5) / layers, float2(cellsX, cellsY), smooth) * byGround;
  // (never all of a far thing hidden: what is lost is held to the most the air may hide)
  float kept = max(a.a, 1 - air.w);
  a.rgb *= (1 - kept) / max(1 - a.a, 1e-4);
  return float4(a.rgb, kept);
}
// A colour at `world` as the eye sees it: through the thick air and through the mist.
float3 ThroughAirTo(float3 color, float3 world) {
  [branch] if (air.x > 0.5) {
    float4 a = AirAt(world);
    return color * a.a + a.rgb;
  }
  color = ThroughAir(color, length(world - cameraPosition));
  float lost = MistLost(world);
  return lost > 0 ? lerp(color, MistColor(), lost) : color;
}
// What the far distance looks like in a direction under a computed sky: the haze at the horizon
// that way. The world beyond the map's edge is lost in it, and the sky's pass shows it below the
// horizon then, so the two meet without a rim.
float3 HorizonHaze(float3 d) {
  float3 c = ComputedSky(normalize(float3(d.x, 0.03, d.z)));
  if (weather.z > 0) c = lerp(c, AirColor(), weather.w * saturate(weather.z * 600));
  return c;
}
// [farsky] In the map's own light, with a world beyond its edge: where its sky's picture is read for what lies below the
// horizon (w: its level): farther down only its tone. (The picture's lower half showed there as it is: brown ground on all
// sides of X1CA_003 from the farthest zoom, and streaks in what the ground past the edge goes over into.)
float FarDown(float3 d) { return beyond.z > 0 ? saturate((-0.1 - d.y) * 4) : 0; }
float4 FarPicture(float3 d) { return float4(d, FarDown(d) * 8); }
float FarTone(float3 d) { return 1 - 0.5 * FarDown(d); }  // (looked down on, the distance is darker than the sky)
// What the world beyond the map's edge goes over into far out: the far distance's colour greyed
// and dimmed (Chris, 2026-10-14: "instead of bright white clouds maybe like its just greyed out").
float3 BeyondGrey(float3 c) {
  if (skyExtra.w > 0.5) return c;  // (cinecam: a cinematic camera's far distance is the horizon's own haze, World::Begin)
  return dot(c, float3(0.3, 0.6, 0.1)) * float3(0.50, 0.52, 0.55);
}
// What of it reaches a surface that faces that way, from all sides.
float3 SkyAmbient(float3 n) {
  return lerp(skyHorizon.rgb * 0.3, skyZenith.rgb * 0.8 + skyHorizon.rgb * 0.2, saturate(n.y * 0.5 + 0.5));
}
// (sky) The far sea (the view's beyondSea; Chris, 2026-10-20, of the strategic view's far edges: "have it be the map
// instead ... vs white bars"): along `d` (unit length, down), where the line of sight meets the sea past the world beyond
// the edge, the sea as the map's deep water looks (water.cpp's modern water: its own deep navy in the light that falls on
// it, its mirror of the sky, darker under the drifting clouds' shadows), dimmed and greyed as the world beyond the edge
// is, seen through the air; lost by its distance in `haze` (what was shown there before: the horizon's haze) as the land
// far off is lost in it. Low toward the horizon it is that haze, as before; from above, the sea.
float3 BeyondSea(float3 d, float3 haze) {
  if (beyondSea.x < 0.5 || skyZenith.w < 0.5 || d.y > -1e-3) return haze;
  float t = (cameraPosition.y - beyondSea.y) / -d.y;
  if (t <= 0) return haze;
  // (the haze thins with the height over the sea: from high up, less of it lies between the eye and the sea below)
  float eye = max(cameraPosition.y - beyondSea.y, 0), thins = max(beyondSea.w, 1);
  float mean = eye > 1 ? thins * (1 - exp(-eye / thins)) / eye : 1;
  float keep = exp(-t * mean * (1 / max(beyondSea.z, 1) + 0.5 * weather.z));
  [branch] if (keep < 0.004) return haze;
  float3 p = cameraPosition + d * t;
  float shadow = CloudShadow(p);
  float3 sunLight = pow(max(sunColor, 0), 2.2) * (lightMultiplier * modern.x);
  float3 sea = float3(0.001, 0.019, 0.058) * (1 + planetWater.rgb) * (SkyAmbient(float3(0, 1, 0)) + sunLight * (saturate(sunDirection.y) * 0.6 * shadow)) * 0.6;
  float3 R = normalize(float3(d.x, max(-d.y, 0.02), d.z));
  sea = lerp(sea, ComputedSky(R) * PlanetMirror(), 0.02 + 0.98 * pow(1 - saturate(-d.y), 5));
  [branch] if (cloudDrift.x > 0.5) sea *= 1 - cloudDrift.w * saturate((1 - shadow) / max(cloudDrift.y, 1e-3));
  sea = lerp(sea, dot(sea, float3(0.3, 0.6, 0.1)), beyondLand.w) * abs(beyond.w);
  return lerp(haze, ThroughAirTo(sea, p), keep);
}
)hlsl";

struct View {
  ViewConstants constants;
  Vec3 eye;        // where levels of detail are measured from (the camera, also in a shadow pass)
  float fovY = 1;
  float farthestZoom = 0;  // [iconzoom] the camera's (Camera::farthestZoom)
  float lodScale = 1;  // [lodscale] the camera's (Camera::lodScale), also in a shadow pass
  // [uplod] how many of the window's pixels one of this view's makes, up and down, when an upscaler brings the scene up
  // (1 / the share it is drawn at; 1 without one): a model's level of detail is chosen by its size in the window's
  // pixels, not by its size in the smaller picture (World::upscaleLod); also in a shadow pass
  float lodPixels = 1;
  int width = 1, height = 1;
  // [fxcutoff] The original's measure for an effect's LODCutoff (CEfxEmitter::CanSeeCam 0x65c436..0x65c488: the blueprint's
  // LODCutoff, +0x4c, against the camera's scaled view row +0x294..+0x2a0 dotted with the emitter's place): the width of the
  // world the view spans at the place's depth, times the LOD scale (GeomCamera3::Init 0x470915..0x470b4f; as
  // StrategicIcons::Measure). Kept from the camera at Make (a shadow pass's copy keeps it, its own matrix aside); a view not
  // made from a camera (widthPerDepth 0) measures the plain distance, as all did before.
  Vec3 cameraBack;
  float widthPerDepth = 0;
  float CutoffMeasure(Vec3 p) const {
    if (widthPerDepth <= 0) return Length(p - eye) * lodScale;
    return Dot(eye - p, cameraBack) * widthPerDepth * lodScale;
  }
  // [shoreline] how far the temporal upscaler's jitter has shifted this picture (Motion::Begin), in its -1..1; 0, 0 without
  float jitterX = 0, jitterY = 0;
  // A camera's backward axis for the shaders that find a place from a pixel and its depth (right, up and back with the
  // camera's plain half angle): with the jitter in it, for a pixel of the shifted picture holds the depth of a place half a
  // pixel beside the plain line of sight. Found along that line, the bed under the water came out higher or lower by a
  // little, which on a flat beach is several pixels sideways, and the foam's edge hopped along the whole shore.
  Vec3 BackForPixels(Vec3 right, Vec3 up, Vec3 back, float tanHalf, float aspect) const {
    return jitterX == 0 && jitterY == 0 ? back : back + right * (jitterX * tanHalf * aspect) + up * (jitterY * tanHalf);
  }
  Vec4 planes[5];  // left, right, bottom, top, near: a point p is inside when dot(plane.xyz, p) + plane.w >= 0
  // A shadow cascade's view only: the square of ground (seen from the sun) that the cascade before
  // it covers. What casts wholly inside that square is in the nearer map already and every surface
  // its shadow can fall on reads that map, so this cascade need not draw it. coveredHalf 0: none.
  Vec3 coveredRight, coveredUp;  // the sun's sideways axes
  float coveredX = 0, coveredY = 0, coveredHalf = 0;
  // A lamp's shadow view only: what is wholly farther than `reach` from `reachFrom` is beyond the
  // lamp's light and need not be drawn. reach 0: no such limit.
  Vec3 reachFrom;
  float reach = 0;
  // And what the lamp rides on is not drawn into its map (a lamp set into a hull would be shadowed
  // by the hull): the thing whose bounding sphere has its middle at `carrier`. hasCarrier false: none.
  Vec3 carrier;
  bool hasCarrier = false;
  float leastPixels = 0;  // [softbounce] more than 0: models smaller than this are not drawn, in place of the renderer's own two limits
  bool CoveredByNearer(Vec3 centre, float radius) const {
    return coveredHalf > 0 && std::fabs(Dot(centre, coveredRight) - coveredX) + radius <= coveredHalf &&
           std::fabs(Dot(centre, coveredUp) - coveredY) + radius <= coveredHalf;
  }

  // Sets the matrix everything is projected with, and the planes that bound what it shows.
  void SetMatrix(const Mat4& m) {
    constants.viewProj = m;
    auto row = [&](int r) { return Vec4{m.m[r][0], m.m[r][1], m.m[r][2], m.m[r][3]}; };
    auto add = [](Vec4 a, Vec4 b, float s) { return Vec4{a.x + b.x * s, a.y + b.y * s, a.z + b.z * s, a.w + b.w * s}; };
    planes[0] = add(row(3), row(0), 1);
    planes[1] = add(row(3), row(0), -1);
    planes[2] = add(row(3), row(1), 1);
    planes[3] = add(row(3), row(1), -1);
    planes[4] = add(row(3), row(2), -1);  // reversed depth: the near plane is z = w
  }

  static View Make(const Camera& camera, int width, int height, float time) {
    View v;
    v.constants = ViewConstants{};
    v.width = width;
    v.height = height;
    v.fovY = camera.fovY;
    v.lodScale = camera.lodScale > 0 ? camera.lodScale : 1.0f;  // [lodscale]
    v.farthestZoom = camera.farthestZoom;
    v.eye = camera.Eye();
    {  // [fxcutoff]
      Vec3 r, u;
      camera.Axes(&r, &u, &v.cameraBack);
      v.widthPerDepth = 2 * std::tan(camera.fovY * 0.5f) * static_cast<float>(width) / static_cast<float>(height > 0 ? height : 1);
    }
    v.SetMatrix(camera.Projection(static_cast<float>(width) / static_cast<float>(height)) * camera.View());
    v.constants.cameraPosition[0] = v.eye.x;
    v.constants.cameraPosition[1] = v.eye.y;
    v.constants.cameraPosition[2] = v.eye.z;
    v.constants.time = time;
    v.constants.viewport[0] = static_cast<float>(width);
    v.constants.viewport[1] = static_cast<float>(height);
    v.constants.viewport[2] = 1.0f / static_cast<float>(width);
    v.constants.viewport[3] = 1.0f / static_cast<float>(height);
    v.constants.sunDirection[1] = 1;
    v.constants.lightMultiplier = 1;
    return v;
  }

  // False when the box lies wholly outside one of the planes.
  bool BoxVisible(Vec3 lo, Vec3 hi) const {
    for (const Vec4& p : planes) {
      float d = p.x * (p.x >= 0 ? hi.x : lo.x) + p.y * (p.y >= 0 ? hi.y : lo.y) + p.z * (p.z >= 0 ? hi.z : lo.z) + p.w;
      if (d < 0) return false;
    }
    return true;
  }
};

}  // namespace render
