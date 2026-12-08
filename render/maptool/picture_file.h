// The map tool's pictures on disk: JPEG by Windows' own encoder, or PNG, by the file's ending.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace maptool {

// `pixels`: 0xAARRGGBB, rows from the top. False and why.
bool WritePicture(const std::string& file, const std::vector<uint32_t>& pixels, int width, int height, std::string* why);
// [unitpaint] `rgba` with its alpha, as a PNG.
bool WritePngAlpha(const std::string& file, const std::vector<uint8_t>& rgba, int width, int height, std::string* why);
bool FileThere(const std::string& file);

}  // namespace maptool
