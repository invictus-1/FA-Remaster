// [clearstream] The streams' clearer look (Chris, 2026-12-16: the streams after the wakes, "the ones sitting on the map are
// kinda wonky so a upgrade is needed"), after the sea's (clear_water.h): pieces laid into the streams' shader as it is
// made, each by its bit of StreamWater::clear (viewer --clear-stream [bits]; 15, all, the default (Chris, 2026-12-16); 0: the shader's text is left as it is,
// byte for byte):
//   1  the water itself: the light's two ways through it, as the sea's, over a bed that can be seen; in place of the murk
//   2  the bed: gravel and stones in patches over the map's ground, pools and shallows, light net from the water's own current
//   4  the current: strands drawn out along the flow and carried by it, faster in the narrows, swells standing over the
//      shallows; white only where something makes it
//   8  the banks: shallow tongues and bays of their own on either side, and a wet margin of changing width
// Looks only: the ribbons, the map's heights and its ground paint are as they were.
#pragma once

#include <string>

namespace render {

// Lays the pieces named by `bits` into the streams' assembled source (after the map's own pieces). All of them or none:
// false, with a line on stderr and the source as it was, when a place they go in is not there exactly once.
bool ApplyClearStream(std::string* source, int bits);

}  // namespace render
