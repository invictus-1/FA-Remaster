// [lean] A surface's shader without what the picture's settings have switched off (2026-12-22, for weak graphics chips: on an
// Intel UHD 630 the ground alone took 153 ms at 320x180, because the one shader that can do every look keeps more values at hand
// than the chip has room for, whatever is on, and its compiler spills them to memory in every pixel; without the parts that are
// off it takes 2 ms there).
// Each switch below is a value of the view's constants that a player's settings hold at one value for the whole game. While all
// of them stand at the value named here (the preset Low), the same source with that value written in draws the same picture (but
// for the rounding of a sum put in another order: a few pixels by one level), and the compiler leaves out what it switches off.
// Anything else on: the full shader, as before. What changes by itself in a game (rain, snow and its shade, night, lights,
// lightning, a cinematic camera) stays a run-time value. World::LeanSettings says it from the options, HeldOff from the numbers.
#pragma once
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include "view.h"

namespace render {

struct HeldSwitch {
  const char* name;  // as the shaders write it: "softShadows.x"
  size_t at;         // in ViewConstants, bytes
  const char* value; // what it is held at, as HLSL
};
#define HELD(field, part, value) {#field "." #part, offsetof(ViewConstants, field) + sizeof(float) * (#part[0] == 'x' ? 0 : #part[0] == 'y' ? 1 : #part[0] == 'z' ? 2 : 3), value}
inline constexpr HeldSwitch kHeldOff[] = {
    HELD(inspect, x, "0.0"),     HELD(softShadows, x, "0.0"), HELD(bounce, x, "0.0"),      HELD(rayEffects, x, "0.0"),
    HELD(leaves, x, "0.0"),      HELD(smokeShadow, x, "0.0"), HELD(rayLights, x, "0.0"),   HELD(air, x, "0.0"),
    HELD(cloudDrift, x, "0.0"),  HELD(driftPicture, w, "0.0"), HELD(screenLight, x, "0.0"), HELD(cloudShadow, x, "0.0"),
    HELD(shadowMask, x, "0.0"),  HELD(skyTable, x, "0.0"),
};
#undef HELD

// Whether every switch stands where the lean shaders hold it.
inline bool HeldOff(const ViewConstants& c) {
  const char* from = reinterpret_cast<const char*>(&c);
  static const bool say = std::getenv("MOHO64_DEBUG_HELD") != nullptr;  // (which ones do not, once a second or so)
  static int asked = 0;
  const bool now = say && asked++ % 60 == 30;
  bool all = c.look > 0.5f;
  for (const HeldSwitch& h : kHeldOff) {
    const float v = *reinterpret_cast<const float*>(from + h.at);
    if (v == std::strtof(h.value, nullptr)) continue;
    all = false;
    if (now) printf("render: held off: %s is %g\n", h.name, static_cast<double>(v));
  }
  return all;
}

// The source with the held values written in, wherever a switch is read by itself. `plainWater`: the water's, with neither World::waterDetail
// nor World::waterFxMirror (Water::lean 2).
inline std::string WithHeldOff(std::string source, bool plainWater = false) {
  auto word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.'; };
  auto put = [&](std::string_view what, std::string_view value) {
    for (size_t at = source.find(what); at != std::string::npos; at = source.find(what, at + 1))
      if ((at == 0 || !word(source[at - 1])) && (at + what.size() == source.size() || !word(source[at + what.size()]))) source.replace(at, what.size(), value);
  };
  for (const HeldSwitch& h : kHeldOff) put(h.name, h.value);
  put("look > 0.5", "true");
  if (plainWater) put("shore.x", "0.0"), put("fxMirror.x", "0.0");
  return source;
}

// (a trial for measuring, never in a player's game) Parts of the shader left out by the names in MOHO64_CUT_GROUND or
// MOHO64_CUT_WATER ("lights,shadow"): what each costs on a card this PC does not have.
inline std::string WithCuts(std::string s, const char* variable) {
  const char* asked = std::getenv(variable);
  if (!asked || !*asked) return s;
  const std::string names = std::string(",") + asked + ",";
  auto cut = [&](const char* name, std::string_view what, std::string_view with, bool all = false) {
    if (names.find(std::string(",") + name + ",") == std::string::npos) return;
    int found = 0;
    for (size_t at = 0; (at = s.find(what, at)) != std::string::npos; at += with.size()) {
      s.replace(at, what.size(), with), ++found;
      if (!all) break;
    }
    printf("render: %s: %s, %d places\n", variable, name, found);
  };
  cut("flat", "float4 PS(VOut i) : SV_Target {\n", "float4 PS(VOut i) : SV_Target {\n  return float4(0.05, 0.1, 0.02, 1);\n");
  cut("flat", "float4 PS(VOut i, out uint coverage : SV_Coverage) : SV_Target {\n",
      "float4 PS(VOut i, out uint coverage : SV_Coverage) : SV_Target {\n  coverage = 0xffffffff;\n  return float4(0.02, 0.05, 0.1, 1);\n");
  cut("lights", "[branch] if (lightGrid.w > 0.5) {\n    float2 g", "[branch] if (false) {\n    float2 g");
  cut("shadow", "float shadow = SunShadowSeen(i.world, base, i.position);", "float shadow = 1;");
  cut("light", "float3 lit = ModernLight(", "float3 lit = ToLinear(albedo.rgb) * saturate(dot(N, sunDirection)) * shadow + creases * roughness * 0.01;\n    if (false) lit = ModernLight(");
  cut("beyond", "return float4(BeyondMap(c.rgb, i.world), c.a);", "return c;");
  cut("air", "return ThroughAirTo(color + small + emission, world);", "return color + small + emission;");
  cut("weather", "[branch] if (weather.x + weather.y > 0) {", "[branch] if (false) {");
  cut("rain", "[branch] if (falling.x > 0 && N.y > 0.6 && toEye < 140) {", "[branch] if (false) {");
  cut("sky", "[branch] if (skyZenith.w > 0.5) {  // the computed sky (sky.h)", "[branch] if (false) {");
  cut("tracks", "[branch] if (tracksInfo.z > 0.5) {", "[branch] if (false) {", true);
  cut("tracks", "[branch] if (look > 0.5 && tracksInfo.z > 0.5) {", "[branch] if (false) {");
  cut("tracks", "[branch] if (true && tracksInfo.z > 0.5) {", "[branch] if (false) {");
  cut("mud", "[branch] if (mudWeight > 0) {", "[branch] if (false) {");
  cut("glow", "if (params.z > 0.5) {\n", "if (false) {\n");
  for (int n = 3; n <= 8; ++n) {
    const std::string k = std::to_string(n);
    cut("layers", "\n  RICH(" + k + ", ", "\n  //(" + k + ", ");
    cut("layers", "\n  OVER(albedo, ALBEDO(" + k + ")", "\n  //(ALBEDO(" + k + ")");
    cut("layers", "\n  OVER(n, NORMAL(" + k + ")", "\n  //(NORMAL(" + k + ")");
  }
  // (the plain water's own parts)
  cut("fine", "[branch] if (fine.x > 0) {", "[branch] if (false) {");
  cut("rain", "[branch] if (falling.x > 0 && distance < 220) {", "[branch] if (false) {");
  cut("shadow", "float shadow = SunShadow(i.world, float3(0, 1, 0)) * CloudShadow(i.world);", "float shadow = CloudShadow(i.world);");
  cut("cloudshadow", "float shadow = SunShadow(i.world, float3(0, 1, 0)) * CloudShadow(i.world);", "float shadow = SunShadow(i.world, float3(0, 1, 0));");
  cut("lace", "float lace = Lace(", "float lace = 0.5;\n  if (false) lace = Lace(");
  cut("net", "float n1 = CloudNoise(float3(q * 1.3 + time * 0.30, time * 0.25));", "float n1 = 0;");
  cut("net", "float n2 = CloudNoise(float3(q * 1.3 - time * 0.25 + 7, time * 0.20 + 3));", "float n2 = 1;");
  cut("floor", "[branch] if (bandHere && groundInfo.x > 0 && all(", "[branch] if (false && all(");
  cut("afloat", "[branch] if (bandHere && afloatCount.x > 0 && groundInfo.x > 0) {", "[branch] if (false) {");
  cut("mirrorsky", "float3 mirror = skyZenith.w > 0.5 ? ComputedSky(R) * PlanetMirror() :", "float3 mirror = true ? float3(0.2, 0.3, 0.4) :");
  cut("marchall", "for (int march = 0; march < marches; ++march) {", "for (int march = 0; march < 0; ++march) {");
  cut("air", "ThroughAirTo(color, i.world), saturate(deep", "color, saturate(deep");
  cut("beyond", "return float4(BeyondMap(color, i.world), 1);", "return float4(color, 1);");
  cut("march", "for (int k = first; k < 14; ++k) {", "for (int k = first; k < first; ++k) {");
  if (names.find(",grad,") != std::string::npos) s = "#define SampleGrad(s, at, x, y) SampleLevel(s, at, 1)\n" + s;  // (no steps, no anisotropic taps)
  return s;
}

}  // namespace render
