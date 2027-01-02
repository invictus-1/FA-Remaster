// [setonsastra] A private study of SETONS_R: its display edits to the ground cover, the trees' leaves and the sea (shader
// text, setons_astra_misc.cpp) and to the sky's numbers and the map's overlay (world.cpp), ported as written behind
// Astra's SETONS_R (World::astraMap; cinematic.h). Off: every shader source the same text as before.
#pragma once

#include <string>

namespace render {

enum class AstraMiscPart { kBlades, kPlants, kModels, kWater };
// Her HLSL put into a shader's source when on (World::astraMap); false (and the source left alone) if it is not as expected.
bool ApplySetonsAstraMisc(std::string* source, AstraMiscPart part, bool on);  // (on: World::astraMap)

namespace astra_misc {
// Whether a map's path is SETONS_R's (case aside): her C++ edits key on that map. [setonsold] Also SETONS_R1's, the one of
// before 27 December 2026 kept as a map of its own: the same shore, streams and outlets, so the same rules, look and masks (its
// grounds, rocks and trees are /maps/SETONS_R/env's).
bool IsSetonsR(const std::string& mapPath);
}  // namespace astra_misc

}  // namespace render
