// The icon of a Windows program file, read without Windows: the game's own exe in the player's install lends the window
// its icon (Window::SetIconFromExe). On Windows the system's calls do it (window.cpp); this is for Linux and Mac
// (window_sdl.cpp). Read as data only: nothing of the file runs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace moho::ui {

struct IconPicture {
  int width = 0, height = 0;
  std::vector<uint8_t> rgba;  // red, green, blue, alpha a pixel, the top row first
};

// The first icon of a program file (the one its file is shown with), its largest picture (of equal sizes the one with
// the most colours); a picture kept as PNG is passed over. False: no such file, no icon in it, or a file that is not
// whole.
bool ReadExeIcon(const uint8_t* file, size_t size, IconPicture* out);
bool ReadExeIcon(const std::string& path, IconPicture* out);

}  // namespace moho::ui
