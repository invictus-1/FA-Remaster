// [setonsastra] A private study of SETONS_R: its ground's edits (the terrain's mesas, scree, turf, wrack, cliffs seen from
// the side and tints; the surround's meadow relief, cliffs, tints and near stone), put into the shaders' sources only with
// Astra's SETONS_R (World::astraMap; cinematic.h). Off: every source as before.
#pragma once

#include <string>

namespace render {

struct AstraLook;  // [setonsv123] (setons_astra_look.h)

// [setonsv123] Where her second part's masks are read. The surround: her rock at t43 (view.h's kMudSlot + 2: neither the
// surround's own nor the frame's). The ground: t0-t43 are all its own or the frame's, so t44 (astLandA) and t45 (astLandB),
// the backends' last two (gfx.h); -1 would leave her ground blocks out and the first part's stand.
inline constexpr int kAstraRockSlot = 43;
inline constexpr int kAstraLandSlot = 44;

// The terrain's source (terrain.cpp, GroundSource: every variant), and the surround's in the map's layers (surround.cpp:
// the detail look and its snow variant; the block-out has none of it). True when off or put in; false, one line said and
// the source left alone, when it is not as expected. [setonsv123] `v123` (her look, enabled) and a slot (>= 0): her
// second part's blocks in place of the first part's point math, her look's prefix and her masks' declarations on top.
bool ApplySetonsAstraGround(std::string* source, bool on, const AstraLook* v123 = nullptr,  // (on: World::astraMap)
                            int landSlot = kAstraLandSlot);
bool ApplySetonsAstraSurround(std::string* source, bool on, const AstraLook* v123 = nullptr, int rockSlot = kAstraRockSlot);

}  // namespace render
