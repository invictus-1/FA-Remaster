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
  float dusk[3] = {1, 1, 1};    // the low sun's on top of it, at sunrise and sunset, and the sky's round it
  float duskPale = 0;           // 0..1: how far the low sun loses its orange, whatever the minute, before `dusk` colours it (1: white)
  float sky[3] = {1, 1, 1};     // the day sky's, and the light it gives into the shadows
  float night[3] = {1, 1, 1};   // the moon's and the night sky's
  float clouds[3] = {1, 1, 1};  // the clouds', on top of the sun's
  float water[3] = {1, 1, 1};   // the water's own colour, shallow and deep, and the sky it mirrors
  std::string climate;          // what changing weather draws from: "temperate", "cold", "dry"; none: as the host says
  float brightness = 1;         // the day's light times this
  float nightBrightness = 1;    // the night's
  float cloudyBrightness = 1;   // the sky's light under a cloudy or foggy day sky times this (what lies in the clouds' shadow has it alone)
  float sunHeight = 55;         // degrees over the horizon at noon
  float glare = 0;              // the sun's mirror image on the water at most this bright (a white surface in the sun: 1); 0: as it is. In the map's own light too
  float opens = -1;             // the hour a game on it begins at; -1: as the host says
  // [planetair] its own weather, each 0 (none, as made) to 1
  float ash = 0;          // grey flakes drifting down (planet_air.h)
  float crystalDust = 0;  // glints in the air, most of them round the map's crystals
  float mist = 0;         // mist on low ground at night and, most of all, in the early morning (the rivers' cuts)
  float steam = 0;        // steam off the wet ground once a rain has stopped
  float dryLightning = 0; // lightning without rain
  float smoke = 0;        // smoke haze: the distance lost sooner, the sky's light a little brown
  float aurora = 0;       // curtains of green light low in the northern sky by night (sky.h), and a little of it on the land
  bool operator==(const PlanetLight&) const = default;
  SkyLight Sky(float hours, float cloudCover, bool tables, bool weather = true) const;  // (`weather`: with its aurora)
};

// As a JSON object, what differs from "as made" only, and back (what is missing or out of its range: as made).
std::string WritePlanetLight(const PlanetLight& planet);
PlanetLight ReadPlanetLight(const JsonValue& json);

}  // namespace render
