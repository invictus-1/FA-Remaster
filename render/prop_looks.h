// [proplooks] The colours of a map's props, changed kind by kind (the map tool's prop_color; kept in an overlay's materials.json,
// "props"): a tree's leaves red and its trunk as it was, a rock's whole surface. Worked out in the shader as a prop's texture is read
// (PropColour below), so every level of it, its far card and the rays' picture of it have the same colour. As made: none changed.
#pragma once
#include <map>
#include <string>
#include <string_view>

#include "json.h"

namespace render {

struct PropLook {
  float color[3] = {-1, -1, -1};  // what it is coloured with, as on the screen; -1: its own colour
  float strength = 1;             // 0 as it was, 1 wholly
  float brightness = 1;
  float also[3] = {-1, -1, -1};   // [texedit] some of them, one here and one there, in a second colour; -1: in their own
  float alsoShare = 0;            // how many of them: 0 none, 1 all
  bool all = false;               // its whole texture; false: only what is green in it (leaves and needles, not trunks)
  // [m1finish] its finish (map_look.h's PropFinishes reads it for the shaders): kept here only so that a save writes it back
  std::string finish;
  int finishVariant = 0;
  float finishTone = 1;           // [finishtone]
  bool operator==(const PropLook&) const = default;
  bool Changes() const { return strength > 0 && (color[0] >= 0 || brightness != 1 || (alsoShare > 0 && also[0] >= 0)); }
  // What PropColour takes: 0..2 the colour, about as bright to the eye as 1, times the brightness (the first below 0: the prop's own
  // colour, times its other way round); 3: 0 not changed, 2 + the strength (3 + it: the whole texture).
  void Shader(float out[4]) const;
  // The same for the second colour (0..2), and 3: how many of them, 0: none.
  void AlsoShader(float out[4]) const;
};

// tree, bush, rock, wreck, other: by a prop's path.
std::string PropKindOf(const std::string& path);

struct PropLooks {
  std::map<std::string, PropLook> by;  // a prop's blueprint path without "_prop.bp", lower case, or tree, bush, rock: all of that kind,
                                       // or grass: the cover that grows on the ground by itself (GroundCover::coverLook)
  bool operator==(const PropLooks&) const = default;
  // The look of the prop whose model a blueprint makes: its own, else its kind's, else none.
  PropLook Of(std::string_view blueprint) const;
};

// As a JSON object, and back (what is out of its range: as made).
std::string WritePropLooks(const PropLooks& looks);
PropLooks ReadPropLooks(const JsonValue& json);

}  // namespace render

// `c` a texel as the texture has it (not linear), `k` PropLook::Shader's four. Light and dark stay; the hue is given. What is green: more
// green than red, softly, so that bark, dead twigs and soil keep theirs.
#define RENDER_PROP_LOOK_HLSL                                                                     \
  "float3 PropColour(float3 c, float4 k) {\n"                                                     \
  "  if (k.w < 1.5) return c;\n"                                                                  \
  "  float part = k.w > 2.995 ? 1 : smoothstep(0.0, 0.12, (c.g - c.r) / max(max(c.r, max(c.g, c.b)), 0.02));\n" \
  "  float strength = saturate((k.w - (k.w > 2.995 ? 3 : 2)) / 0.99);\n"                          \
  "  float3 to = k.x < 0 ? c * -k.x : dot(c, float3(0.299, 0.587, 0.114)) * k.xyz;\n"             \
  "  if (k.x >= 0) to += (c - dot(c, float3(0.299, 0.587, 0.114))) * 0.2;\n" /* (a little of its own changes of hue) */ \
  "  return saturate(lerp(c, to, part * strength));\n"                                            \
  "}\n"
