// [m1look] A map's look file: look.json in the map's own folder (/maps/<name>/look.json, found as the surround's json
// beside it), read by World::Open for the map it opens (not in the campaign's own look, World::legacyMap). A private
// study of Mission 1 laid its map out with these numbers; here they are the parts of it the renderer takes:
//   streets  [m1streets] the map's albedo decals laid as streets with the default decal mode ("normals"), by texture
//   road     [m1road] the streets' look in the decals' shader: 2 and up worn with ash and grit, 4 with two drifts of ash
//   yard, gap  [m1road] where those two drifts lie (x, z)
//   birds    [m1roost] the gulls' roosts in place of the random tries: x, z, how many birds, how far they range
//   foam     [m1foam] the shore's foam in the modern water's shader: 1, 2 or 3
// Every other key is left for later parts. A key that is missing or not as expected leaves its part off; a file that is
// not there leaves everything off.
#pragma once

#include <string>
#include <vector>

namespace render {

struct MapLook {
  std::vector<std::string> streets;  // [m1streets] textures, normalised (lower case, forward slashes, from the root)
  struct Road {
    int level = 0;          // [m1road] 0 none; 1 laid as they are; 2 worn; 3 more worn; 4 and the drifts
    bool drifts = false;    // (level 4 and both yard and gap given)
    double yard[2] = {0, 0}, gap[2] = {0, 0};
  } road;
  struct Roost {
    float x = 0, z = 0;
    int birds = 0;
    float reach = 0;
  };
  std::vector<Roost> birds;  // [m1roost]
  int foam = 0;              // [m1foam] 0 none; 1, 2, 3 the study's three modes

  // Reads the file's text (json.h). False, with why in `why` and everything off, when it is not JSON.
  bool Read(const std::string& text, std::string* why);
  bool Any() const { return !streets.empty() || road.level > 0 || !birds.empty() || foam > 0; }
  // Whether a map decal's texture is one of the streets (its path normalised as the list's).
  bool Street(const std::string& texture) const;
  // A short account of what was read, for the log line.
  std::string Describe() const;
};

// [m1road] The streets' look put into a decals' shader source (decals.cpp, DecalSource) when road.level is 2 or more:
// true and nothing done below that; false, with one line in the log and the source as it was, when the source is not
// as expected.
bool ApplyRoadLook(std::string* source, const MapLook::Road& road);
// [m1foam] The shore's foam put into the modern water's shader source (water.cpp, ModernPipeline) when `foam` is 1 to 3
// (the mode given to the shader in groundInfo.z): the same rules.
bool ApplyShoreFoam(std::string* source, int foam);

}  // namespace render
