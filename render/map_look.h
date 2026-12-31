// [m1look] A map's look file: look.json in the map's own folder (/maps/<name>/look.json, found as the surround's json
// beside it), read by World::Open for the map it opens (not in the campaign's own look, World::legacyMap). A private
// study of Mission 1 laid its map out with these numbers; here they are the parts of it the renderer takes:
//   streets  [m1streets] the map's albedo decals laid as streets with the default decal mode ("normals"), by texture
//   road     [m1road] the streets' look in the decals' shader: 2 and up worn with ash and grit, 4 with two drifts of ash
//   yard, gap  [m1road] where those two drifts lie (x, z)
//   birds    [m1roost] the gulls' roosts in place of the random tries: x, z, how many birds, how far they range
//   foam     [m1foam] the shore's foam in the modern water's shader: 1, 2 or 3
//   ground   [m1ground] the ground's look in its shader (terrain.cpp, ApplyGroundLook): her basalt ladder, 1 to 8, with her
//            crest / face pair of layers 4 and 5 at every level; `water` the height it is measured from (her water-level
//            band at 5 and up), and at 7 and 8 the basin's wall: round `wall` (x, z), its face toward `strike` (x, z), its
//            swatch `tile` world units, at 8 its relief times `gain` (else 0.84)
//   scenery_lod  [scenlod] how many times as far its trees, rocks and plants count as standing for their levels of detail (0.25 to
//            8; 1: as units), in place of World::sceneryLod's own rule: for a map whose own trees have rough simpler levels
// Every other key is left for later parts. A key that is missing or not as expected leaves its part off; a file that is
// not there leaves everything off.
#pragma once

#include <map>  // [m1crest] [m1finish]
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "json.h"  // [m1finish] (ReadPropFinishes)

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
  struct Ground {
    // [m1ground] 0 none; 1 to 8 her ladder (0 also where `water` is missing; at most 6 where the wall's three are not all
    // there; at most 7 without `gain`)
    int level = 0;
    double water = 0;                        // (1 and up)
    double wall[2] = {0, 0}, strike[2] = {0, 0};  // (7 and up)
    double tile = 0;                         // (7 and up: more than 0)
    double gain = 0;                         // (8)
    // [siderock] "rock_from_the_side": the ground layers, 0 to 8, whose pictures are laid against the face on steep ground instead of from
    // above (terrain.cpp, ApplySideRock), as bits; 0 none. Not together with `level`. Such a map's ground also keeps its small shapes on
    // slopes (World::slopeRelief), which these readings need.
    unsigned side = 0;
  } ground;

  float sceneryLod = 0;  // [scenlod] "scenery_lod"; 0: none given

  // Reads the file's text (json.h). False, with why in `why` and everything off, when it is not JSON.
  bool Read(const std::string& text, std::string* why);
  bool Any() const { return !streets.empty() || road.level > 0 || !birds.empty() || foam > 0 || ground.level > 0 || ground.side || sceneryLod > 0; }
  // Whether a map decal's texture is one of the streets (its path normalised as the list's).
  bool Street(const std::string& texture) const;
  // A short account of what was read, for the log line.
  std::string Describe() const;

  // [m1crest] The study's crest models (aliases.json beside the look file, read only with it: World::Open): a map prop's
  // blueprint -> the model it is drawn by instead, and that model's slope form at the places slopes.json lists (x, z; matched
  // as the study did, x * 100 and z * 100 rounded). A blueprint's value is the crest's path, its slope form then named after
  // it ("<crest>_slope_prop.bp"), or [crest, slope form] for one named otherwise.
  struct CrestPair {
    std::string model, slope;  // (normalised; slope "": none)
  };
  std::map<std::string, CrestPair> crests;           // by the blueprint, normalised
  std::set<std::pair<long long, long long>> slopes;  // the places, in hundredths
  // Reads the two files' text (`places` may be empty: no slope forms). False, with why and no crests, when one is not JSON.
  bool ReadCrests(const std::string& aliases, const std::string& places, std::string* why);
  // The model a map prop of `blueprint` standing at (x, z) is drawn by: its crest, or the crest's slope form at a listed place;
  // null where none is given (every map without crests: at once).
  const std::string* Crest(const std::string& blueprint, float x, float z) const;
  // The crest whose slope form `model` is (null: none): drawn in its place when that form cannot be read.
  const std::string* CrestOfSlope(const std::string& model) const;
};

// [m1finish] The finishes an overlay's materials.json gives props: in its "props", an entry's "finish" ("ash_bush",
// "dust_strip", "fractures") and "finish_variant" (0 or 1), the entries named as prop_looks.h's (a blueprint path without
// "_prop.bp", or tree, bush, rock). A private study of Mission 1's shader parts for them, put into the models' shaders only
// when some prop of the map has one (MeshRenderer::finishes): ash_bush a bush's leaves in her palette, its 512-px leaf pictures
// cut a little more at a middle distance and its light kept from glaring; dust_strip dust over a dark strip (her two numbers
// alike); fractures a rock's face cracked and darkened, variant 0 her first (half, with fissures), 1 her second (stronger,
// without); its "finish_tone" (0.05 .. 4, 1 = as it is) how bright the rock colour it lays over the prop's own is: the entry's
// "brightness" reaches the prop's own only.
struct PropFinishes {
  // By an entry's name: what each draw of its props gives the shader (kind6.y, which reads below 0 as none elsewhere):
  // -(2 * finish + variant), finish 1 ash_bush, 2 dust_strip, 3 fractures; 0 an entry without one. [finishtone] Its fraction,
  // under a half: finish_tone / 8.5, none for 1
  std::map<std::string, float> by;
  bool Any() const;
  // The code of a prop drawn by the blueprint `drawn` that the map gives as `given` (the same, but for the season's): as
  // PropLooks::Of with World::SetPropLooks's season, the drawn's own entry, else the given's own, else its kind's; 0: none
  float Of(const std::string& drawn, const std::string& given) const;
  std::string Describe() const;
};
PropFinishes ReadPropFinishes(const JsonValue& props);
// [m1finish] Her blocks put into a models' shader source (mesh_renderer.cpp, MeshRenderer::Init): true, or false with one line
// in the log and the source as it was when it is not as expected.
bool ApplyPropFinishes(std::string* source);

// [m1road] The streets' look put into a decals' shader source (decals.cpp, DecalSource) when road.level is 2 or more:
// true and nothing done below that; false, with one line in the log and the source as it was, when the source is not
// as expected.
bool ApplyRoadLook(std::string* source, const MapLook::Road& road);
// [m1foam] The shore's foam put into the modern water's shader source (water.cpp, ModernPipeline) when `foam` is 1 to 3
// (the mode given to the shader in groundInfo.z): the same rules.
bool ApplyShoreFoam(std::string* source, int foam);

}  // namespace render
