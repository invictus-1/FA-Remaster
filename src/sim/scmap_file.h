// A whole map file (.scmap, versions 53, 56 and 60) in named fields, read and written back: the map tool's. What is read
// and not changed is written byte for byte, unnamed numbers included. (The simulation's own reader is sim/terrain.h, the
// picture's render/scmap.h; neither uses this one.)
//
//   ScmapFile m;
//   if (!m.Read(bytes, &why)) ...
//   m.props.push_back({"/env/evergreen/props/trees/pine06_s1_prop.bp", {x, y, z}, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}});
//   if (!m.Write(&bytes, &why)) ...
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace moho {

struct ScmapFile {
  template <size_t N>
  using Floats = std::array<float, N>;

  struct Named {  // an environment cube map: "<default>", "<aeon>", ...
    std::string name, file;
  };
  struct Layer {
    std::string texture;  // empty: not used
    float scale = 4;
  };
  struct OldLayer {  // version 53
    std::string albedo, normal;
    float albedoScale = 4, normalScale = 4;
  };
  struct Wave {  // one of the water's four moving normal maps
    Floats<2> movement{};
    std::string texture;
  };
  struct WaveGenerator {  // the waves on a shore
    std::string texture, ramp;
    Floats<3> position{};
    float rotation = 0;
    Floats<3> velocity{};
    Floats<10> rest{};  // lifetimes, periods, scales, frames
  };
  struct Decal {
    int32_t id = 0, type = 0;  // type: 1 albedo, 2 normals, ...
    std::vector<std::string> textures;
    Floats<3> scale{}, position{}, rotation{};
    float cutoffLod = 0, nearCutoffLod = 0;
    int32_t army = -1;
  };
  struct DecalGroup {
    int32_t id = 0;
    std::string name;
    std::vector<int32_t> decals;
  };
  struct Prop {
    std::string blueprint;
    Floats<3> position{};
    Floats<9> axes{};  // x, y, z
    Floats<3> scale{};
  };
  struct Sky {  // version 60
    Floats<3> position{};
    float horizonHeight = 0, scale = 0, subHeight = 0;
    int32_t subDivisionsAxis = 0, subDivisionsHeight = 0;
    float zenithHeight = 0;
    Floats<3> horizonColor{}, zenithColor{};
    float decalGlow = 0;
    std::string albedo, glow;
    std::vector<Floats<10>> planets;  // position 3, rotation, scale 2, uv 4
    std::array<uint8_t, 3> middleColor{};
    float cirrusMultiplier = 0;
    Floats<3> cirrusColor{};
    std::string cirrusTexture;
    std::vector<Floats<5>> cirrusLayers;  // frequency 2, speed, direction 2
    float clouds = 0;
  };

  std::array<int32_t, 3> head{};  // 2, 0xbeeffeed, 2
  Floats<2> size{};               // the width and height again
  std::array<uint8_t, 6> headEnd{};
  std::string preview;  // a .dds, as every `std::string` named a picture here

  int32_t version = 0, width = 0, height = 0;  // in cells
  float heightScale = 1.0f / 128;
  std::vector<uint16_t> heights;  // (width + 1) * (height + 1)
  uint8_t afterHeights = 0;       // (not in 53)
  std::string shader, background, skyCubemap;
  std::string environment;          // 53: one cube map
  std::vector<Named> environments;  // 56 and 60

  float lightingMultiplier = 0;
  Floats<3> sunDirection{}, sunAmbience{}, sunColor{}, shadowFill{};
  Floats<4> specular{};
  float bloom = 0;
  Floats<3> fogColor{};
  float fogStart = 0, fogEnd = 0;

  uint8_t hasWater = 0;
  float waterElevation = 0, waterDeep = 0, waterAbyss = 0;
  Floats<3> waterColor{};
  Floats<2> waterColorLerp{};
  float refraction = 0, fresnelBias = 0, fresnelPower = 0, unitReflection = 0, skyReflection = 0, sunShininess = 0, sunStrength = 0;
  Floats<3> waterSunDirection{}, waterSunColor{};
  float sunReflection = 0, sunGlow = 0;
  std::string waterCubemap, waterRamp;
  Floats<4> waveRepeat{};
  std::array<Wave, 4> waves;
  std::vector<WaveGenerator> waveGenerators;

  std::string tileSet;              // 53
  std::vector<OldLayer> oldLayers;  // 53: lower, the strata, upper last
  std::array<int32_t, 6> minimap{};  // 56 and 60: the contour interval and five colours
  float after56 = 0;                 // 60
  std::array<Layer, 10> albedo;      // 56 and 60: lower, 8 strata, upper
  std::array<Layer, 9> normal;       // 56 and 60: lower, 8 strata
  std::array<int32_t, 2> afterLayers{};

  std::vector<Decal> decals;
  std::vector<DecalGroup> decalGroups;
  std::array<int32_t, 2> normalMapSize{};
  std::vector<std::string> normalMaps;  // pictures
  int32_t afterNormalMaps = 0;          // 53
  std::string maskLow, maskHigh;        // pictures: the strata's weights, 1..4 and 5..8 (53: the first only)
  std::vector<std::string> waterMaps;   // pictures
  std::vector<uint8_t> foam, flatness, depthBias;  // (width / 2) * (height / 2)
  std::vector<uint8_t> terrainTypes;               // width * height
  Sky sky;                                         // 60
  std::vector<Prop> props;
  std::string rest;  // what a file has after its props

  // The fields change only when the whole file is understood. False with a piece of a sentence.
  bool Read(std::string_view file, std::string* why);
  // False where a field does not fit the map's size or version, or a text holds a zero byte; *file is then untouched.
  bool Write(std::string* file, std::string* why) const;
};

}  // namespace moho
