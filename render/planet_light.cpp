// (planet_light.h)
#include "planet_light.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace render {

namespace {

struct Colour {
  const char* name;
  float (PlanetLight::*value)[3];
};
const Colour kColours[] = {{"sun", &PlanetLight::sun}, {"dusk", &PlanetLight::dusk}, {"sky", &PlanetLight::sky}, {"night", &PlanetLight::night}, {"clouds", &PlanetLight::clouds}, {"water", &PlanetLight::water}};
struct Field {
  const char* name;
  float PlanetLight::*value;
  float low, high;
};
const Field kFields[] = {{"brightness", &PlanetLight::brightness, 0, 4}, {"night_brightness", &PlanetLight::nightBrightness, 0, 8}, {"cloudy_brightness", &PlanetLight::cloudyBrightness, 0.25f, 4}, {"sun_height", &PlanetLight::sunHeight, 18, 90}, {"glare", &PlanetLight::glare, 0, 4}, {"dusk_pale", &PlanetLight::duskPale, 0, 1}, {"opens", &PlanetLight::opens, 0, 24},
                         {"ash", &PlanetLight::ash, 0, 1}, {"crystal_dust", &PlanetLight::crystalDust, 0, 1}, {"aurora", &PlanetLight::aurora, 0, 1},
                         {"mist", &PlanetLight::mist, 0, 1}, {"steam", &PlanetLight::steam, 0, 1}, {"dry_lightning", &PlanetLight::dryLightning, 0, 1}, {"smoke", &PlanetLight::smoke, 0, 1}};

std::string Number(float v) {
  char text[32];
  snprintf(text, sizeof text, "%.5g", static_cast<double>(v));
  return text;
}

}  // namespace

SkyLight PlanetLight::Sky(float hours, float cloudCover, bool tables, bool weather) const {
  SkyLight s = SkyAt(hours, cloudCover, tables, sunHeight);
  if (*this == PlanetLight{}) return s;
  auto colour = [](const float (&c)[3], float bright) { return Vec3{c[0] * bright, c[1] * bright, c[2] * bright}; };
  auto tint = [](Vec3* v, Vec3 by) { *v = {v->x * by.x, v->y * by.y, v->z * by.z}; };
  // (the day's and the night's go over into each other as the stars come out)
  const Vec3 day = colour(sky, brightness), dark = colour(night, nightBrightness), air = day * (1 - s.night) + dark * s.night;
  Vec3 sunlight = colour(sun, brightness);
  const Vec3 own = colour(clouds, 1);
  {  // (the dusk's: all of it with the sun some 10 degrees up and lower, none from 25)
    const float t = std::clamp((0.42f - s.body.y) / 0.25f, 0.0f, 1.0f), low = t * t * (3 - 2 * t);
    const Vec3 by{1 + (dusk[0] - 1) * low, 1 + (dusk[1] - 1) * low, 1 + (dusk[2] - 1) * low};
    tint(&sunlight, by);
    if (duskPale > 0) {
      auto pale = [this, low](Vec3* v) { *v = *v * (1 - duskPale * low) + Vec3{1, 1, 1} * ((0.2126f * v->x + 0.7152f * v->y + 0.0722f * v->z) * duskPale * low); };
      if (!s.moon) pale(&s.color), pale(&s.cloudLight), pale(&s.glow);
      if (!s.cloudMoon) pale(&s.cloudSun);
      pale(&s.sunDisc);
    }
    if (!s.moon) {
      tint(&s.glow, by);
      tint(&s.horizon, {std::sqrt(by.x), std::sqrt(by.y), std::sqrt(by.z)});
    }
    tint(&s.sunDisc, by);
  }
  for (Vec3* v : {&s.zenith, &s.horizon, &s.glow}) tint(v, air);
  tint(&s.color, s.moon ? dark : sunlight);
  tint(&s.cloudLight, s.moon ? dark : sunlight);
  tint(&s.cloudSun, s.cloudMoon ? dark : sunlight);
  tint(&s.cloudLight, own);
  tint(&s.cloudSun, own);
  tint(&s.sunSky, day);
  tint(&s.moonSky, dark);
  tint(&s.sunDisc, colour(sun, 1));
  s.grey *= (air.x + air.y + air.z) / 3;
  if (cloudyBrightness != 1) {  // (from a fair sky's cover on, all of it at a fog's)
    const float t = std::clamp((cloudCover - 0.35f) / 0.25f, 0.0f, 1.0f), by = 1 + (cloudyBrightness - 1) * t * t * (3 - 2 * t) * (1 - s.night);
    s.zenith = s.zenith * by;
    s.horizon = s.horizon * by;
    s.grey *= by;
  }
  s.faint *= nightBrightness;
  if (weather && smoke + ash > 0) {
    const float by = std::min(smoke + 0.35f * ash, 1.0f);
    const Vec3 brown{1 + 0.07f * by, 1 - 0.05f * by, 1 - 0.34f * by};
    for (Vec3* v : {&s.zenith, &s.horizon, &s.color}) tint(v, brown);
  }
  if (weather && aurora > 0) {  // [planetair] (a fair night's: the clouds hide it)
    s.aurora = aurora * s.night;
    const float on = s.aurora * (1 - 0.8f * cloudCover);
    s.zenith = s.zenith + Vec3{0.02f, 0.30f, 0.14f} * (on * 0.6f * (s.zenith.x + s.zenith.y + s.zenith.z) / 3);
    s.horizon = s.horizon + Vec3{0.02f, 0.45f, 0.20f} * (on * (s.horizon.x + s.horizon.y + s.horizon.z) / 3);
  }
  return s;
}

std::string WritePlanetLight(const PlanetLight& planet) {
  const PlanetLight plain;
  std::string in;
  auto add = [&in](const char* name, const std::string& value) { in += (in.empty() ? "\"" : ", \"") + std::string(name) + "\": " + value; };
  for (const Colour& c : kColours) {
    const float(&v)[3] = planet.*c.value;
    if (v[0] != 1 || v[1] != 1 || v[2] != 1) add(c.name, "[" + Number(v[0]) + ", " + Number(v[1]) + ", " + Number(v[2]) + "]");
  }
  for (const Field& f : kFields)
    if (planet.*f.value != plain.*f.value) add(f.name, Number(planet.*f.value));
  if (!planet.climate.empty()) add("climate", "\"" + planet.climate + "\"");
  return "{" + in + "}";
}

PlanetLight ReadPlanetLight(const JsonValue& json) {
  PlanetLight planet;
  auto within = [](const JsonValue& v, float low, float high, float* to) {
    if (v.kind == JsonValue::Number && v.number >= low && v.number <= high) *to = static_cast<float>(v.number);
  };
  for (const Colour& c : kColours)
    if (json[c.name].items.size() == 3)
      for (size_t k = 0; k < 3; ++k) within(json[c.name].items[k], 0, 4, &(planet.*c.value)[k]);
  for (const char* c : {"temperate", "cold", "dry"})
    if (json["climate"].StringOr("") == c) planet.climate = c;
  for (const Field& f : kFields) within(json[f.name], f.low, f.high, &(planet.*f.value));
  return planet;
}

}  // namespace render
