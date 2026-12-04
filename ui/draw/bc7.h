// BC7 (DXGI_FORMAT_BC7_UNORM / _SRGB) blocks to pixels, on the processor: the interface's pictures that the
// visuals track writes as BC7 with Microsoft's texconv (the remastered loading screens, 2026-12-04:
// <remasters>/_ui/export/moho64/loading/*.dds). Written from the format's description (Direct3D 11's BC7 format,
// modes 0-7); its result checked texel for texel against texconv's own decoding of the same file
// (docs/ui-options-layout.md, "Loading Screens"). Ours.
#pragma once
#include <cstddef>
#include <cstdint>

namespace moho::ui {

// One 16-byte block to its 16 texels, rows from the top, 0xAARRGGBB. A block of no mode (its first byte 0) gives
// transparent black, as the format says.
void DecodeBc7Block(const uint8_t block[16], uint32_t out[16]);

// `blocks`: ((w + 3) / 4) * ((h + 3) / 4) blocks of 16 bytes, rows of blocks from the top; `out`: w * h texels.
void DecodeBc7(const uint8_t* blocks, int w, int h, uint32_t* out);

}  // namespace moho::ui
