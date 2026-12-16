// Remastered units' files made for this engine (four levels, meshes of more than 65,535 vertices,
// their LabPBR textures and lights list), as the visuals track lays them out: one folder per unit,
//   <root>/<ID>/export/moho64/<ID>_lod0.scm ... , textures/<ID>_lab_*.dds, <ID>_lights.bp
// A host mounts them before it opens the world, and ModelCache then uses them in place of the
// unit's own model (the same place a single previewed unit is put: /preview/<id>).
#pragma once
#include <string>
#include <vector>

namespace moho {
class Vfs;
}

namespace render {

// Also mounts the remastered effects' folder there (_effects/export/moho64, effect_files.h) at
// /remastered, unless it holds a file named HOLD.
// Mounts every unit's folder found under `root` that has a first level and no file named HOLD
// (the visuals track puts one into a folder that must not be used). Returns how many.
// `effectsDespiteHold`: the effects' folder even with a HOLD in it (the viewer's effects test stand:
// the visuals track keeps working on effects that games must not see yet).
// And the remastered ground (_terrain/export/moho64: its remap.json and materials) at kRemasteredTerrain, unless it
// holds a HOLD (`terrainDespiteHold`: even then, for looking at it before games may).
// `without`: units left out (ids in lower case): a model on trial stands in their place, and none of our files may mix with its own.
int MountRemasters(moho::Vfs* vfs, const std::string& root, bool effectsDespiteHold = false, bool terrainDespiteHold = false, const std::vector<std::string>* without = nullptr);
// Where the remastered ground is mounted (Terrain reads its remap.json there).
inline constexpr const char* kRemasteredTerrain = "/remastered-terrain";
// [grime] Where the units' shared grime layers are mounted (unit_grime.h): <root>/_unitgrime/export/moho64, unless it holds a HOLD.
inline constexpr const char* kRemasteredUnitGrime = "/remastered-unitgrime";
// [mapprops] Where maps' drawn-only files are mounted: <root>/_maps (a map's folder below it, as under /maps). A prop's blueprint
// that only the picture draws (a campaign map's remastered surround) must stay out of /maps, whose blueprints the simulation
// reads; ModelCache::Blueprint reads /maps/<map>/... from here where /maps lacks it.
inline constexpr const char* kRemasteredMaps = "/remastered-maps";

}  // namespace render
