// A surface's shader without what the picture's settings have switched off (2026-12-22, for weak graphics chips: on an Intel
// UHD 630 the ground alone took 236 ms at 320x180, 242 times a 1050 Ti's, because the one shader that can do every look keeps
// more values at hand than the chip has room for, whatever is on: its compiler spills them to memory in every pixel).
// Each switch below is a value of the view's constants that a player's settings hold at one value for the whole game. While all
// of them stand at the value named here, the same source with that value written in is the same picture, and the compiler
// leaves out what it switches off. Anything else on: the full shader, as before. What changes by itself in a game (rain, snow,
// night, lights, lightning) stays a run-time value.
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
    HELD(shadowMask, x, "0.0"),  HELD(skyExtra, w, "0.0"),    HELD(snowShade, x, "0.0"),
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

// The source with the held values written in, wherever a switch is read by itself.
inline std::string WithHeldOff(std::string source) {
  auto word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.'; };
  auto put = [&](std::string_view what, std::string_view value) {
    for (size_t at = source.find(what); at != std::string::npos; at = source.find(what, at + 1))
      if ((at == 0 || !word(source[at - 1])) && (at + what.size() == source.size() || !word(source[at + what.size()]))) source.replace(at, what.size(), value);
  };
  for (const HeldSwitch& h : kHeldOff) put(h.name, h.value);
  put("look > 0.5", "true");
  return source;
}

}  // namespace render
