// flat_beach.h: [flatbeach] what the modern water's shader is given besides on a map with wide flat beaches (Surf::FlatBeaches)
// while the surf wets the beach (SURF_WET). Every other map's water keeps its source as it is, to the letter, and with it the
// shaders made for it.
//
// On such a map the ground's pass wets nothing near the water's level (Surf::GroundBand): a beach rising a few tenths of a unit
// over thirty was dark and blotchy all over. What lay on that band's darkness is done here instead: the last of the water, the
// waves' run-up and the swell run over sand as wet as WetBeach has it beside them, with no pale line of dry sand between the
// two, and no ragged bright spots farther up where the swell alone stood over the flat land.
#pragma once
#include <string>

namespace render {

// True: every piece laid in. False: a place was not met; the source as it came.
inline bool ApplyFlatBeach(std::string* source) {
  struct Piece {
    const char *at, *with;
  };
  static const Piece kPieces[] = {
      // (surf.h, SurfAt) from 6 units inland on the run-up's fall over the land too, not the still water's height
      {"  [branch] if (s.shown <= 0) return s;\n",
       "  [branch] if (s.shown <= 0) {\n"
       "    s.lift = clamp(min(d, 0) * kSurfSwash, -0.2, 0) * onMap;\n"
       "    return s;\n"
       "  }\n"},
      // (the modern water) a pixel's samples whose ground stands a hand's breadth out of the water kept as well: left out they
      // showed the dry sand. The map's own ground alone, not a hull's side
      {"      if (i.world.y + level - WorldAt(i.position.xy, SCENE_DEPTH(pixel, k)).y <= 0) coverage &= ~(1u << k);\n",
       "      float3 dry = WorldAt(i.position.xy, SCENE_DEPTH(pixel, k));\n"
       "      float out0 = dry.y - (i.world.y + level), room = min(0.1 + grain * 0.5, 0.35);\n"
       "      [branch] if (out0 >= 0) {\n"
       "        if (out0 > room || groundInfo.x <= 0 || dry.y - GroundUnder(dry.xz) > room) coverage &= ~(1u << k);\n"
       "      }\n"},
      {"  float3 under = behind.SampleLevel(samplerLinearClamp, bent, 0).rgb;\n",
       "  float3 under = behind.SampleLevel(samplerLinearClamp, bent, 0).rgb;\n"
       "  float wetEdge = 1;  // how dark the sand is that the last of the water thins out to\n"},
      // the bed soaked as WetBeach has it, over what the ground's band laid there (its formula); in rain and under lying snow
      // less at the water's edge, as WetBeach there
      {"      soaked /= 0.6;\n",
       "      float had = lerp(1, 0.6, saturate(1 - (soakGround - shore.y + (CloudNoise(float3(bedBent.xz * 0.7, 2.5)) - 0.5) * shore.z * 0.8) / shore.z) *\n"
       "                                   (1 - smoothstep(0, kSoakDepth, shore.y - soakGround)));\n"
       "      float weathered = lerp((1 - 0.25 * weather.x) * (1 - weather.y), 1, saturate((1 - had) / 0.4));\n"
       "      float want = lerp(1, soaked, SurfWetAt(bedBent.xz, soakGround, surfaceColor.w, mapSize.xy, surfArea, surfLook, surfLook2).wet * surfLook3.y * weathered);\n"
       "      soaked = min(want, had) / had;\n"
       "      wetEdge = lerp(1, soaked, onBed * (1 - smoothstep(0, kSoakDepth, soakDeep)));\n"},
      {"  color = lerp(behind.SampleLevel(samplerLinearClamp, uv, 0).rgb, ThroughAirTo(color, i.world), saturate(deep / 0.035));\n",
       "  color = lerp(behind.SampleLevel(samplerLinearClamp, uv, 0).rgb * wetEdge, ThroughAirTo(color, i.world), saturate(deep / 0.035));\n"},
  };
  std::string s = *source;
  for (const Piece& p : kPieces) {
    const std::string at = p.at;
    const size_t where = s.find(at);
    if (where == std::string::npos || s.find(at, where + 1) != std::string::npos) return false;
    s.replace(where, at.size(), p.with);
  }
  *source = std::move(s);
  return true;
}

// The same maps' water without the surf (Weather Effects off, or the preset Low): a dip of up to a tenth of a unit counts as
// dry, as Surf::GroundBand has it with the surf. Drawn by its depth alone such a film lay over the flat land as small pools and
// pale patches of shore foam that came and went. True: laid in; false: the source as it came.
inline bool ApplyFlatShallows(std::string* source) {
  static const std::string at = "ThroughAirTo(color, i.world), saturate(deep / 0.035));\n";
  const size_t where = source->find(at);
  if (where == std::string::npos || source->find(at, where + 1) != std::string::npos) return false;
  source->replace(where, at.size(), "ThroughAirTo(color, i.world), saturate((deep - 0.1) / 0.06));\n");
  return true;
}

}  // namespace render
