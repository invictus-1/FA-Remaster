// [setonsastra] The streams' part of a private study of SETONS_R's display (setons_astra_stream.cpp): only with
// Astra's SETONS_R (World::astraMap; cinematic.h); off, nothing is changed.
#pragma once

#include <string>

namespace render {

// Her HLSL put into the streams' shader source (StreamWater::Prepare), when on; false (one line printed, the source left
// as it is) if the source is not as expected.
bool ApplySetonsAstraStream(std::string* source, bool on);  // (on: World::astraMap)

}  // namespace render
