// The map tool's pictures on disk: JPEG by Windows' own encoder, or PNG, by the file's ending.
#pragma once
#include <cstdint>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace maptool {

// `pixels`: 0xAARRGGBB, rows from the top. False and why.
bool WritePicture(const std::string& file, const std::vector<uint32_t>& pixels, int width, int height, std::string* why);
// [unitpaint] `rgba` with its alpha, as a PNG.
bool WritePngAlpha(const std::string& file, const std::vector<uint8_t>& rgba, int width, int height, std::string* why);
bool FileThere(const std::string& file);
// Said where a file that is there cannot be opened: taken for one that was never saved, the next save would go over it.
inline std::string HeldNow(const std::string& file) { return file + " is there, but cannot be opened just now (another program may hold it): try again in a moment"; }
// A file's or folder's name as text; "" for one that is no Unicode text (string() throws there, and that would end the program).
inline std::string NameOf(const std::filesystem::path& name) {
  try {
    return name.string();
  } catch (const std::exception&) {
    return {};
  }
}

}  // namespace maptool
