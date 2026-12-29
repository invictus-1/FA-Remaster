// [streamice] Ice on the streams (Chris, 2026-12-29, of his big test: "Water from tiny streams should be frozen on always
// snow maps. ... Like the top layer."): while snow lies, a sheet of ice closes over a stream's water, from its banks to its
// middle, as the snow comes to lie (from a third of a covering to about two thirds) and back as it thaws. Snow blown over it
// along the banks, bare grey ice with cracks in the middle; no wet margin beside it. Where the stream runs steep (rapids, a
// fall, a cascade and the pools between its drops) the water runs on, open, and its white water with it. Lakes and the sea
// are drawn elsewhere (water.cpp, winter_water.h) and stay open.
//
// Pieces laid last into the streams' finished source (after setons_astra_stream.cpp's and clear_stream.cpp's), whichever of
// those are in it. With no snow lying, or StreamWater::ice off, every piece leaves the values as they were.
#pragma once

#include <string>

namespace render {

// All of the pieces or none: false, with a line on stderr and the source as it was, when a place they go in is not there
// exactly once.
bool ApplyStreamIce(std::string* source);

}  // namespace render
