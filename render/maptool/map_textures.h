// [texedit] The ground's textures for the map tool's editing: a texture's main colours (what layer_edit's `pick` is chosen from), and
// materials of one's own: one of ours with its changes, kept as a small recipe in the tool's folder, never as a picture.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "../layer_looks.h"

namespace maptool {

// A .dds as RGBA, BC7 too: its first level no more than `most` pixels a side.
bool DdsPixels(const std::string& dds, int most, std::vector<uint8_t>* out, int* width, int* height);

struct TextureColour {
  float color[3];  // as the texture has it
  float share;     // of the texture
};
// At most six, the largest share first; none: the file cannot be read here.
std::vector<TextureColour> MainColours(const std::string& dds);

// The texture's own colour at a place of it (0..1 across, wrapping). False: it cannot be read here. Each file is kept once read.
class TextureColours {
 public:
  bool At(const std::string& path, const std::function<std::string(const std::string&)>& read, float u, float v, float out[3]);

 private:
  struct Picture {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
  };
  std::map<std::string, Picture> pictures_;
};

// <folder>/<name>.json, by name.
std::map<std::string, render::LayerLook> ReadMaterials(const std::string& folder);

}  // namespace maptool
