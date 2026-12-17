// [clearwater] The modern water's clearer look (Chris, 2026-12-16, on before / after films: "the new looks really good"): four pieces laid into the modern water's
// shader as it is made, each by its bit of Water::clearWater (viewer --clear-water [bits]; 15, all, the default; 0: the
// shader's text is left as it is, byte for byte):
//   1  the shallows by the light's two ways through the water: down to the bed along the sun's bent way, up to the eye along
//      the line of sight's, each colour lost by its own share; what the water scatters back of it on the way is its own
//      colour. In place of one path and the turquoise laid over the bed.
//   2  the net of light on the bed from the waves over it (the ocean's squares): where their curvature gathers the sun's
//      rays. In place of two noises crossing, where the sea runs; still water keeps those.
//   4  the wind in lanes and gusts: calmer and rougher water lying along the wind.
//   8  the short waves crossing from a second way as well, more in one patch than in the next.
// Written for this renderer from the textbook optics (Snell's bend, Beer's law, single scattering, the Jacobian of the
// refracted rays); looks only, nothing of the simulation.
#pragma once

#include <string>

namespace render {

// Lays the pieces named by `bits` into the modern water's assembled source. All of them or none: false, with a line on
// stderr and the source as it was, when a place they go in is not there exactly once.
bool ApplyClearWater(std::string* source, int bits, bool ocean);

}  // namespace render
