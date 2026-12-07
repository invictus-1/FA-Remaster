// [planet] A map's own planet under our computed sky (sky.h): the sun's, the sky's, the night's and the clouds' colours, how bright
// its day and night are, how high its sun climbs. As made, all of it is our own sky. The map tool sets it live; it is kept in an
// overlay's materials.json ("planet"). Changes the light the scene and the sky are drawn with, no shader.
#pragma once
#include <string>

#include "json.h"
#include "sky.h"

namespace render {

struct PlanetLight {
  float sun[3] = {1, 1, 1};     // the sunlight's red, green and blue times this
  float sky[3] = {1, 1, 1};     // the day sky's, and the light it gives into the shadows
  float night[3] = {1, 1, 1};   // the moon's and the night sky's
  float clouds[3] = {1, 1, 1};  // the clouds', on top of the sun's
  float brightness = 1;         // the day's light times this
  float nightBrightness = 1;    // the night's
  float sunHeight = 55;         // degrees over the horizon at noon
  float opens = -1;             // the hour a game on it begins at; -1: as the host says
  bool operator==(const PlanetLight&) const = default;
  SkyLight Sky(float hours, float cloudCover, bool tables) const;
};

// As a JSON object, what differs from "as made" only, and back (what is missing or out of its range: as made).
std::string WritePlanetLight(const PlanetLight& planet);
PlanetLight ReadPlanetLight(const JsonValue& json);

}  // namespace render
