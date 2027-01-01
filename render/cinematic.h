// [cinematic] Astra's Takumi "cinematic" lighting (her private study, 12-15: mode 3 with SKY116, DEPTH116, SEA113, REACH118
// and MOUNTAIN121 at .20), re-made here as an OPTION beside Modern, OFF unless asked for (Chris, 12-15: nothing visual
// becomes a default before he has seen matched films): units' bare metal a broader sky and sun reflection (v112 black.hlsl),
// the ground a little sky fill in its shade (v107 lobe.hlsl, LAND107), highlights over 1.1 rolled off more gently (v107
// Film101), the sea's bright sky mirror held back (v113 sea.hlsl), its far mirror joined to the sky (v118 reach.hlsl) and
// distant ridges mirrored from the picture where rays show none (v121 mountain.hlsl, .20); and the viewer's sky from tables
// (SKY116) with her air (DEPTH116, main.cpp). Her work lights and capture fixture are not part of it.
// [densebranch] Her Cybran shield pattern "Dense branches" (pass74), shown where a bubble is hit, the same way.
// Both set before the pipelines are made (the viewer's --cinematic, --no-dense-branch-shields). Off: every source as before.
// Dense branches ON by default (Chris, 2026-12-16: "that should be on since it's apart of shield effects and each faction has
// that"); the old pattern is the opt-out.
#pragma once

#include <string>

namespace render {

inline int cinematicLight = 0;           // 0: off; 3: the chosen set
inline bool denseBranchShields = true;  // [densebranch] (on by default; the interface's option may turn it off)
// [setonsdefault] Astra's SETONS_R map look (run 77's edits, her ground, water, plants, streams and heights): the game's only
// SETONS_R since 12-16 (Chris: "in game its just Astra's version"). Each World takes it at Open, for SETONS_R alone
// (World::astraMap, handed to its terrain, water, ground cover, models, streams and surround), so another map is drawn as before.
// The viewer's --setons-ours turns it off, for our own comparisons.
inline bool setonsAstraMap = true;
// Her SETONS_R LIGHT (her planet light, sky fill, haze, sun shafts and her ground materials' light set): off unless asked for
// (the viewer's --setons-run77; the Lighting Prototype's kSetons).
inline bool setonsAstraLight = false;
// [legacycampaign] The original campaign maps (SCCA_*, X1CA_*) in their own look: none of a remaster's map files taken for them,
// its sculpted surround (and the props only that names), the map's overlay (heights, props, paint, ground values, planet light)
// and its entry in the remastered ground's remap.json. Per world at Open (World::legacyMap); off by default: the remaster is the
// campaign's look, the legacy one a player's choice (the interface's "Legacy Campaign Look"; the viewer's --legacy-campaign).
// Set it only with no world shown or loading, as setonsAstraLight.
inline bool legacyCampaignLook = false;
// [legacycore] The same for the game's own skirmish maps (SCMP_*, X1MP_*): our ground, scenery, light, water colours and land
// outside left out, the map as the original has it (the interface's "Legacy Map Look"; the viewer's --legacy-maps). Off by
// default; SETONS_R and other maps are not touched. Read as legacyCampaignLook is, as a map is begun.
inline bool legacyCoreLook = false;

// [lightproto] Astra's lighting as ONE player's choice in the game (Chris 12-16: "have it be a option I can mess with in game ...
// add these as astras as a new cinematic prototype so when I do the big test I get another look"). kOff: ours. kCinematic: her
// cinematic lighting (cinematicLight 3), the sky from tables and her air, on every map. kSetons: that and her Seton's light
// (setonsAstraLight: on SETONS_R her planet light, sky fill, haze, shafts and materials; elsewhere as kCinematic; her map look is
// SETONS_R's own in any case). SetLightPrototype sets the switches above: before a picture's pipelines are made, and before a map
// is opened (her materials are read then). WorldPicture::SetLightPrototype puts her sky and air on its worlds.
enum class LightPrototype { kOff = 0, kCinematic = 1, kSetons = 2 };
inline LightPrototype lightPrototype = LightPrototype::kOff;
void SetLightPrototype(LightPrototype p);
// Her air (DEPTH116), on an Air (air.h): the viewer's --cinematic and the game's prototype alike.
template <class AirT>
void PutAstraAir(AirT* a) {
  a->dust = .00044f, a->thinsOver = 72.f, a->skyInAir = .83f, a->sunInAir = .9f;
  a->sunForward = .68f, a->pointsInAir = 5.1f, a->lampsInAir = 51.f;
}

enum class CinematicPart { kUnits, kGround, kPresent, kWater };
// Her HLSL put into a shader's source (cinematic.cpp), when on; false (and the source left alone) if it is not as expected.
bool ApplyCinematic(std::string* source, CinematicPart part);
bool ApplyDenseBranches(std::string* source);
bool ApplySetons77(std::string* source, CinematicPart part, bool on);  // [setons77] (kGround, kWater; on: World::astraMap)

}  // namespace render
