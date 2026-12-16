// [cinematic] Astra's Takumi "cinematic" lighting (her private study, 12-15: mode 3 with SKY116, DEPTH116, SEA113, REACH118
// and MOUNTAIN121 at .20), re-made here as an OPTION beside Modern, OFF unless asked for (Chris, 12-15: nothing visual
// becomes a default before he has seen matched films): units' bare metal a broader sky and sun reflection (v112 black.hlsl),
// the ground a little sky fill in its shade (v107 lobe.hlsl, LAND107), highlights over 1.1 rolled off more gently (v107
// Film101), the sea's bright sky mirror held back (v113 sea.hlsl), its far mirror joined to the sky (v118 reach.hlsl) and
// distant ridges mirrored from the picture where rays show none (v121 mountain.hlsl, .20); and the viewer's sky from tables
// (SKY116) with her air (DEPTH116, main.cpp). Her work lights and capture fixture are not part of it.
// [densebranch] Her Cybran shield pattern "Dense branches" (pass74), shown where a bubble is hit, the same way.
// Both set before the pipelines are made (the viewer's --cinematic, --dense-branch-shields). Off: every source as before.
#pragma once

#include <string>

namespace render {

inline int cinematicLight = 0;           // 0: off; 3: the chosen set
inline bool denseBranchShields = false;  // [densebranch]
inline bool setonsRun77 = false;         // [setons77] --setons-run77 (cinematic.cpp, world.cpp)
inline bool setonsRun77OurLight = false;  // [setonsastra] --setons-run77-our-light: her map (ground, water, plants, streams) under OUR light
                                          // (not her planet light, sky fill, haze or shafts), to compare maps alone

enum class CinematicPart { kUnits, kGround, kPresent, kWater };
// Her HLSL put into a shader's source (cinematic.cpp), when on; false (and the source left alone) if it is not as expected.
bool ApplyCinematic(std::string* source, CinematicPart part);
bool ApplyDenseBranches(std::string* source);
bool ApplySetons77(std::string* source, CinematicPart part);  // [setons77] (kGround, kWater)

}  // namespace render
