// [setonsastra] A private study of SETONS_R: its ground's edits (the terrain's mesas, scree, turf, wrack, cliffs seen from
// the side and tints; the surround's meadow relief, cliffs, tints and near stone), put into the shaders' sources only with
// Astra's SETONS_R (World::astraMap; cinematic.h). Off: every source as before.
#pragma once

#include <string>

namespace render {

// The terrain's source (terrain.cpp, GroundSource: every variant), and the surround's in the map's layers (surround.cpp:
// the detail look and its snow variant; the block-out has none of it). True when off or put in; false, one line said and
// the source left alone, when it is not as expected.
bool ApplySetonsAstraGround(std::string* source, bool on);  // (on: World::astraMap)
bool ApplySetonsAstraSurround(std::string* source, bool on);

}  // namespace render
