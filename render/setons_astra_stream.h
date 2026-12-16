// [setonsastra] The streams' part of a private study of SETONS_R's display (setons_astra_stream.cpp): only with
// Astra's SETONS_R (World::astraMap; cinematic.h); off, nothing is changed.
#pragma once

#include <string>

namespace render {

// Her HLSL put into the streams' shader source (StreamWater::Prepare), when on; false (one line printed, the source left
// as it is) if the source is not as expected.
bool ApplySetonsAstraStream(std::string* source, bool on);  // (on: World::astraMap)
// [setonsv123] Her second part on a source the first has changed: her masks' declarations and her six sites in place of the
// first part's point math, then `prefix` (AstraLook::Prefix) before it all. False (one line printed, the source left as it
// is: the first part) if a site is not found or the prefix is empty.
bool ApplySetonsV123Stream(std::string* source, const std::string& prefix);

}  // namespace render
