// [smalllights] Windows and small lights on a unit's surface (part_light): rows of lit panes, lamps or a lit strip in a frame of their own.
// Their values are of the kit's presets (kind light) and of a part; lengths are in panes' heights where nothing else is said.
#pragma once
#include <array>
#include <functional>
#include <string>
#include <vector>

#include "../view.h"
#include "shape_values.h"

namespace maptool {

struct RawPart;

struct LightShape {
  std::string pane = "square";   // square, cut, round, strip (one as long as its frame)
  std::string frame = "shared";  // one round them all; each; none
  std::string play = "steady";   // pulse, blink, run (along the row), alternate
  std::string runs = "forward";  // reverse: to the row's start
  std::string inside;            // the tone of the frame's inner walls ("": dark)
  float height = 0, scale = 1;   // a pane's, world units (0: by the unit's size, times scale)
  float width = 1.4f;            // a pane's; a strip's that has one place: its length
  float columns = 0, alone = 5;  // panes side by side (0: as many as fit the line; at one place: alone)
  float rows = 1, gap = 0.5f, rowGap = 0.5f;
  float rim = 0.3f, raise = 0.2f, depth = 0.14f;  // the frame round them: how wide, how far out of the hull; how deep the panes lie in it
  float corner = 0.15f, cornerSides = 1;          // the frame's corners, of half its height; 1: cut, more: round
  float hood = 0, bulge = 0, slant = 0;           // a lip over each pane; a lens; how far its top end leans along the row
  float lit = 1, vary = 0, seed = 1;              // the share of panes that shine; how unlike in brightness they are; which ones
  float period = 2, low = 0.1f, steps = 6;        // play: seconds; how strong at its weakest; run: groups along the row
  bool operator==(const LightShape&) const = default;
};
bool ReadLight(const render::JsonValue& v, LightShape* shape, std::string* why);  // what is not given stays
std::string LightJson(const LightShape& shape);
int LightGroups(const LightShape& shape);  // that shine by themselves

struct LightTones {  // places of the palette
  int own = 0, inside = 0, glass = 0;
  std::array<int, 4> lit = {};  // from the brightest down, by `vary`
};
// One frame with its panes, in its own axes: x along the row, y up, z out of the hull.
struct LightField {
  float height = 1, length = 1;  // a pane's height; from end to end, the frame with it
  int columns = 1, first = 0;    // of a row of `all`, this one begins at `first` (frames of their own)
  int all = 1, row = 0, rows = 1;
  std::function<render::Vec3(float x, float y, float z)> place;
  std::function<float(float x, float y)> foot;  // how far down the hull is there, 0 or below
  std::function<bool(float x0, float x1)> bent;  // it is not straight between them
  int bone = 0;
  std::vector<int> groups;  // the bones its panes ride on (LightGroups of them)
  bool flip = false, backward = false;  // backward: x runs against the row as it was drawn
};
float FrameHeight(const LightShape& shape, float height, int rows);
float FrameEnd(const LightShape& shape, float height, int rows);  // from its end to its first pane
// `level`: 0 all of it, 1 no cut edges, 2 a plain lit line in its frame, 3 without it. `outline`: the frame's.
void AddLights(const LightShape& shape, const LightTones& tones, const LightField& field, int level, RawPart* raw, std::vector<std::array<float, 2>>* outline);

}  // namespace maptool
