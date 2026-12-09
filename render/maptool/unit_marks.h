// [unitpaint] Markings (a stroke of kind "mark"): stencilled letters and numbers, stripes, chevrons, a band, an arrow, a ring, worn like
// old paint. Laid in a box on the surface as a vent is; the letters are our own, drawn here as lines, no font file is read.
#pragma once
#include <string>

namespace maptool {

struct UnitStroke;

// How wide a text is, times its letters' height.
float MarkTextWidth(const std::string& text);
// False: a letter it cannot write (`why` says which). Letters A to Z, 0 to 9, space, - . / are known; small ones are written large.
bool MarkTextOk(const std::string& text, std::string* why);
bool MarkShapeOk(const std::string& shape);  // text, stripes, chevrons, band, arrow, ring

struct MarkInk {
  float cover = 0;
  bool second = false;  // in the stroke's second colour
};
// The mark at a place of its box: x along it, y up it, from its middle, model units. `grain`: how big the wear's chips are, model units.
MarkInk MarkAt(const UnitStroke& s, float x, float y, float grain);

}  // namespace maptool
