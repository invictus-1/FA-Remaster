// [unitpaint] Painting on a unit (the paint_ commands): panel lines, bolts, vents and colour, in layers over the unit's own paint.
// A stroke is kept as values, and its points on the MODEL at rest (bone, place, normal), never on its texture: a unit baked anew lays
// its texture out afresh, and its strokes still lie where they were. PaintSheet works the strokes out into pictures of the unit's
// texture, the touched tiles only; UnitSkin lays those over the unit's own textures on the graphics card and has the model wear them.
// The unit's files are only read.
#pragma once
#include <array>
#include <bitset>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../gfx.h"
#include "../models.h"
#include "../textures.h"
#include "unit_finish.h"

namespace maptool {

struct PaintPoint {
  int bone = 0;               // of Model::bones
  render::Vec3 at, normal;    // model units, the model at rest
  bool starts = false;        // not joined with the point before it
  bool operator==(const PaintPoint& o) const;
};

struct UnitStroke {
  uint32_t id = 0, layer = 0;
  std::string kind;  // line, bolts, vent, brush, fill, mark (unit_marks.h), wear (more or less of the finish's wear where it goes), contour (an armour joint: a groove, each side raised its own height), plating (an area of small raised plates on a dark bed), heat (metal stained by heat along its path, from the nozzle out: soot, blue, purple, straw) (its points: the corners; two: a rectangle's opposite ones; one: its middle)
  std::vector<PaintPoint> points;
  std::vector<std::vector<PaintPoint>> more;  // and the same on other faces like the one it is on
  bool mirror = false;  // on the unit's other side too
  // World units: a line's, a brush's or a bolt's width; a vent's, a fill's of one point. spacing: from bolt to bolt, from vent to vent. height: a vent's, a fill's.
  float size = 0, spacing = 0, height = 0;
  float depth = 1;     // of its relief, times the usual; a line, a fill: in (below 0: out); bolts: out (below 0: in)
  float edge = 0.5f;   // pale worn edges, 0..1
  float turn = 0;      // a vent's, a rectangle's, degrees
  int slats = 5;
  int lines = 1;                 // a line's: so many side by side, spacing apart
  float plain = 0;               // a fill's: how much of the old relief under it goes
  int count = 0;                 // bolts, vents in a row: so many (0: by spacing)
  float softness = 0.3f;         // a brush's
  float strength = 1;            // of all of it, 0..1
  float color[3] = {-1, -1, -1};  // as on the screen; below 0: none of its own
  int army = -1;                 // a brush's: 1 the army's colour, 0 none of it, -1 as it is
  float roughness = -1, metal = -1;  // 0..1; below 0: as it is
  MetalFinish finish;               // a finish's (its points: none on the whole unit; roughness, metal: what its play is about)
  PanelSeams seams;                 // of kind seams; its points as a finish's
  std::string shape = "text", text;  // a mark's: text, stripes, chevrons, band, arrow, ring; its letters
  float color2[3] = {-1, -1, -1};    // a mark's second colour (stripes', chevrons', a ring's middle); below 0: none
  float wear = 0.35f;                // a mark's, 0..1
  int stripes = 5;                   // a mark's stripes or chevrons
  bool stencil = true;               // a mark's letters with the stencil's gap
  float amount = 0.5f;               // a wear brush's: more of the finish's wear (up to 1) or less (down to -1, clean); a heat stain's strength, 0..1
  // A contour's (its size: the joint's width; lines and spacing: so many side by side): each side of its joint raised, left and right of its
  // way seen from outside, world units. Plating: raise[0] its plates'.
  float raise[2] = {0, 0};
  float smallest = 0, largest = 0, gap = 0;  // plating: its plates' sides, the joints between them; world units
  float uneven = 0.5f;                        // plating: how much its plates differ, 0..1
  int seed = 1;                               // plating's
  std::string style = "cybran";               // plating: uef (rows of rectangles, rivets) or cybran (chamfered, some L and stepped plates)
  bool Lined() const { return kind == "line" || kind == "contour"; }  // a groove along its path
  bool Area() const { return kind == "fill" || kind == "plating"; }   // its points the corners of a shape
  bool Brushed() const { return kind == "brush" || kind == "wear" || kind == "heat"; }  // laid along its path with a soft edge
  // A mark's: on a face that slopes its tops point up the slope, and only on a nearly level one at the nose (new ones; those kept before 2026-12-09 are without it).
  bool slopeUp = false;
  // A contour's: run on past its first / last place to the flat face's edge: run, run_first, run_last ("": no). ran: 1 its first point, 2 its last is that run's.
  std::string ends;
  int ran = 0;
  // [lines] Where it came from: "" drawn (by hand or by a command), import (lines_import: a layout of plates or the original's own lines), gen (made by a recipe).
  std::string origin;
  uint32_t set = 0;  // [generate] of which LineSet (0: none; one changed by hand leaves its set and stays as it is)
  bool Boxed() const { return kind == "vent" || kind == "mark"; }  // laid in a box of size by height at each point
  bool Over() const { return kind == "finish" || kind == "seams"; }  // laid over faces by values, not drawn
  int& On() { return kind == "seams" ? seams.on : finish.on; }
  int On() const { return kind == "seams" ? seams.on : finish.on; }
  bool operator==(const UnitStroke&) const = default;
};

struct PaintLayer {
  uint32_t id = 0;
  std::string name;
  bool show = true;
  float strength = 1;
  bool operator==(const PaintLayer&) const = default;
};

// [generate] (line_maker.h) How lines are made on a plate; world units.
struct LineRule {
  // faction: cybran, uef, aeon or seraphim. pattern: full, border; cybran's traces, cuts, web; uef's panels, ribs; aeon's flow, brackets, sweeps, circuit; seraphim's rings, ovals, veins. open: how often a border is left out, open on a side or has corners uncut, 0 never. slots, grilles: on a plate, at most. inset 0: by the plate. angle: how a trace steps aside, cut: how cuts stand, degrees to the plate's long way.
  std::string faction = "cybran", pattern = "full";
  float density = 0.5f, inset = 0, angle = 30, cut = 60, corners = 1, open = 0.5f;
  float gap = 0.01f, raise = 0.005f;
  int border = 1, bands = 1, slots = 1, grilles = 1, seed = 1;
  bool operator==(const LineRule&) const = default;
};

// Lines made together (lines_generate), kept so that they can be made again with other values.
struct LineSet {
  uint32_t id = 0, layer = 0;
  LineRule rule;
  bool cell = false;                  // only the closed part, between the lines that are there, each place lies in
  bool whole = false, mirror = true;  // every plate of the unit of `least` (its width, a share of the unit's) and more; on the other side too
  float bend = 20, least = 0.025f;     // what turns no more than so many degrees from a plate's largest triangle is one with it
  std::vector<PaintPoint> plates;     // a place on each (none: `whole`)
  std::vector<PaintPoint> section;    // only within these corners, on the first one's plate (none: all of it)
  bool operator==(const LineSet&) const = default;
};

struct UnitPaint {
  std::vector<PaintLayer> layers;    // bottom up
  std::vector<UnitStroke> strokes;  // within a layer, bottom up
  uint32_t next = 1;                 // the next layer's or stroke's id
  // [lines] The original's own painted lines wiped out (lines_wipe): how much, 0..1 (0: none), and how they are found in its texture: darker by
  // `wipeContrast` than what is round them within `wipeWidth` pixels (0: 2; 3 at 2048 pixels and more). Where they are, the unit's own colour,
  // relief and material are those of the plain plate beside them; what is painted lies over that.
  // Lamps and coloured markings stay; vents, treads and bolts go only under what is drawn.
  // Only those under what is drawn (within a line's width of a groove sunk here: a contour's joint, a line), or all of them (`wipeAll`).
  float wipe = 0, wipeContrast = 0.05f;
  int wipeWidth = 0, wipeNear = 0;  // wipeNear: how near a groove, in the texture's pixels (0: wipeWidth's)
  bool wipeAll = false;
  std::vector<LineSet> sets;  // [generate]
  bool operator==(const UnitPaint&) const = default;
  const PaintLayer* Layer(uint32_t id) const;
  const UnitStroke* Stroke(uint32_t id) const;
  size_t Bytes() const;
};

// The stroke on each of its faces, one by one.
std::vector<UnitStroke> PaintCopies(const UnitStroke& stroke);
// The stroke's points and their twins' on the other side (two lists, or one).
std::vector<std::vector<PaintPoint>> PaintSides(const UnitStroke& stroke, const render::Model& model);
// Across and up on a surface of that normal: up as high as it goes (on a deck: ahead), then turned by so many degrees.
// `level`: how nearly straight up a face looks (its normal's y) before its up is the unit's nose and no longer up the face.
void SurfaceAxes(render::Vec3 normal, float turn, render::Vec3* across, render::Vec3* up, float level = 0.7f);
render::Vec3 FlatNormalAt(const render::UnitSurface& surface, const PaintPoint& point);  // the flat face's own there, not the smoothed one
// Where the surface is nearest to a place, both in model units; its texture place in `uv`. `bone`: of this one only (-1: any).
bool NearestOn(const render::UnitSurface& surface, render::Vec3 place, int bone, PaintPoint* point, float uv[2]);
// The same, `from` nearest, outside (nearest of what no plate covers), or a side the unit is looked at from: front, back, left, right,
// above, below (the first of it through that place). False: nothing there.
bool PlaceOn(const render::UnitSurface& surface, render::Vec3 place, const std::string& from, PaintPoint* point);
// [lines] Where a path, its points close together, leaves the part its longest run lies on: onto one more than `least` above it (over > 0) or
// under it, or where it breaks off, nothing being near in between (over 0). Edges and bends it goes round are no such place. Model units.
struct PaintStray {
  render::Vec3 from, to;
  float over = 0;
  int bone = 0;
};
std::vector<PaintStray> StraysOf(const render::UnitSurface& surface, const std::vector<PaintPoint>& path, float least);
// Points a straight line or a flat plate does not need left out (`least`: how far off, model units).
std::vector<PaintPoint> Simpler(const std::vector<PaintPoint>& points, float least);
// The newest stroke shown at a point of the surface (`more`: model units round it that count too); 0: none.
uint32_t StrokeOn(const UnitPaint& paint, const render::Model& model, const PaintPoint& point, float more);
// How many other places of the unit wear the same piece of texture as where the stroke lies: what is painted there shows on them too
// (mirrored, maybe). Its own twin on the other side does not count. 0: none, or the stroke is too long to tell. folds: set when
// the stroke's own stretch lies twice on the texture (a plate whose halves share it mirrored, the stroke over its middle).
int SharedPlaces(const render::UnitSurface& surface, const UnitStroke& stroke, const render::Model& model, bool* folds = nullptr);
// How much of a boxed stroke (a mark, a vent) lies on the face it was put on, 0 .. 1: the rest hangs over the face's edges onto
// faces turned away or set back, where it is not laid (it is cut). 1 for other kinds.
float BoxOnFace(const render::UnitSurface& surface, const UnitStroke& stroke, const render::Model& model);
// So many plates a plating stroke lays (none: not one).
int PlateCount(const UnitStroke& stroke, const render::Model& model);
// A stroke's outlines: lines of places at rest, each with its bone.
std::vector<std::vector<PaintPoint>> PaintOutline(const UnitStroke& stroke, const render::Model& model);

class UnitFaces;
struct FaceSeams;
struct SeamMarks;

class PaintSheet {
 public:
  enum Ink { Color, Relief, Material, Tint, Inks, Worn = Tint };  // (Worn: those that have a texture of the unit's own)
  // `second`: laid out by the mesh's second texture places. `inks`: a bit for each picture it makes.
  PaintSheet(std::shared_ptr<const render::UnitSurface> surface, int width, int height, bool second, unsigned inks);
  // The pictures as this paint has them; what was touched, in tiles (Tile() a side), as rectangles in pixels.
  struct Rect {
    int x = 0, y = 0, width = 0, height = 0;
  };
  std::vector<Rect> Paint(const UnitPaint& paint, const render::Model& model);
  int Width() const { return width_; }
  int Height() const { return height_; }
  bool Second() const { return second_; }
  // RGBA, rows from the top. Color: the colour and how much of it. Relief: the slope as a normal map has it, red along the texture's u and
  // green along its v (128: none), blue the height (128: none; 127 steps are a hundredth of the unit's size), alpha how much of the old
  // relief is gone. Material: roughness, metal, the army's colour (128 as it was, 255 all, 0 none), alpha how much of the first two.
  const std::vector<uint8_t>& Picture(Ink ink) const { return pictures_[ink]; }
  // Tint (empty without a finish): red, green, blue times 2 is what the unit's own colour is taken times, before the colour goes over it.
  float Texel() const { return texel_; }  // a pixel's size on the model, model units (the middle one of its triangles')

 private:
  struct Prim {  // a piece of a stroke's path, or a dab (b = a)
    render::Vec3 a, b, na, nb;
  };
  struct Side {
    std::vector<Prim> prims;
    std::vector<std::array<float, 2>> corners;  // a fill's, along across and up from prims[0].a
    float narrow = 0, slack = 0;                // a fill's: its smaller side; how far off its plane the surface may be
    std::bitset<256> bones;
    std::vector<std::pair<render::Vec3, render::Vec3>> axes;  // across and up: each vent's, a fill's
    std::vector<uint8_t> ends;  // a contour's, by piece: 1 its path begins there, 2 ends there
    std::vector<std::pair<float, float>> along;  // a heat stain's, by piece: how far along its path it begins and ends, 0..1
    bool twin = false;          // the mirrored one
  };
  struct Entry {
    uint32_t tile = 0;
    int tx = 0, ty = 0;  // before the texture's repeating
    uint32_t triangle = 0, side = 0, first = 0, count = 0;
  };
  struct Made {
    UnitStroke of;            // its sizes in model units
    UnitStroke from;          // as it is in the paint
    uint64_t number = 0;      // [kept] this making's own
    float scale = 1;          // the model's then
    std::vector<Side> sides;
    std::vector<Entry> entries;  // by tile
    float slack = 0, measure = 1;  // measure: a finish's
    std::vector<uint32_t> prims;
    std::map<int, std::shared_ptr<const FaceSeams>> seams;  // by face
    int longWay = 0;  // plating: along across (0) or up (1)
    std::vector<float> rows;                  // plating: where its rows begin across its long way, and where the last ends; model units
    std::vector<std::vector<float>> cuts;     // plating: where each row's plates begin along it, and where the last ends
  };
  struct Triangle {
    float u[3], v[3];       // in pixels
    float inverse = 0;      // of twice its area there
    float texel = 0;        // a pixel's size on it
    uint32_t corner[3];
    uint32_t number = 0;    // of UnitSurface::corners
  };
  struct Drop;
  struct Pixel;
  struct Laid {  // what a stroke leaves at one pixel of a tile
    uint32_t at;
    float cover, color[3], leanU, leanV, height, flat, material, army;
  };
  struct Kept {  // [kept] of a tile: each stroke's part, by its number
    std::map<uint64_t, std::vector<Laid>> strokes;
    size_t bytes = 0;
    uint32_t painted = 0, when = 0;
  };
  void Work(const Made& made, uint32_t tile, std::vector<Drop>* scratch, std::vector<Laid>* laid) const;
  void LetKeptGo();
  template <class F>
  void Each(const Entry& entry, F&& pixel) const;
  void LayFinish(const Made& made, uint32_t tile, float strength, const std::vector<float>& worn, std::vector<Pixel>* pixels) const;
  void LaySeams(const Made& made, uint32_t tile, float strength, std::vector<Pixel>* pixels) const;
  std::map<int, SeamMarks> MarksOn(const Made& seams, const std::vector<std::pair<std::shared_ptr<const Made>, float>>& strokes) const;
  const UnitFaces& Faces() const;
  mutable std::shared_ptr<const UnitFaces> faces_;
  std::shared_ptr<const Made> Make(const UnitStroke& stroke, const render::Model& model) const;
  void PaintTile(uint32_t tile, const std::vector<std::pair<const Made*, float>>& strokes);
  void FillGutter(uint32_t tile);
  bool DropAt(const Made& made, const Entry& entry, render::Vec3 p, render::Vec3 n, float texel, float far2, Drop* drop) const;
  float Slack(const Made& made, const Side& side) const;  // how far over a face a piece may lie and still be on it
  float Far2(const Made& made, const Side& side, float texel) const;  // past this from a piece, squared, DropAt finds nothing of it

  std::shared_ptr<const render::UnitSurface> surface_;
  int width_, height_, tile_ = 64, across_ = 0;
  bool second_;
  float extent_ = 1, texel_ = 0;
  std::vector<Triangle> triangles_;
  std::vector<uint16_t> near_;  // for each pixel outside the unit's pieces the way to the nearest one inside (x and y, plus 64; 0: far off)
  std::vector<uint8_t> pictures_[Inks];
  std::map<uint32_t, std::shared_ptr<const Made>> made_;
  std::vector<std::pair<std::shared_ptr<const Made>, float>> now_;  // what the pictures show
  std::vector<Kept> kept_;                                          // [kept] by tile
  mutable uint64_t numbers_ = 0;
  uint32_t round_ = 0;
};

// A painted unit's textures on the card. Draw within a frame, before its passes.
class UnitSkin {
 public:
  explicit UnitSkin(std::string unit) : unit_(std::move(unit)) {}
  void Draw(render::gfx::Device& device, render::ModelCache& models, render::TextureCache& textures, const UnitPaint& paint);
  void LetGo(render::gfx::Device& device, render::ModelCache& models);  // the model in its own textures again
  const PaintSheet* Sheet(PaintSheet::Ink ink) const { return sheets_.empty() || at_[ink] < 0 ? nullptr : sheets_[static_cast<size_t>(at_[ink])].get(); }
  int Finer(PaintSheet::Ink ink) const { return finer_[ink]; }  // [finer] how many times finer than its own texture its sheet is
  bool Shows(const UnitPaint& paint) const { return !sheets_.empty() && drawn_ == paint; }
  render::gfx::Texture Worn(PaintSheet::Ink ink) const { return worn_[ink]; }
  // [lines] Where the old painted lines are (a byte a pixel of the unit's own colour texture, 0 none, 255 all; empty: none) and how far round
  // a pixel of it the plain plate is looked for, in its pixels. Laid with the paint's `wipe` at the next Draw.
  // (128: only under what is drawn, never by `wipeAll` alone). side: where the army's colour lies; a wiped pixel takes its plate from its own side.
  void SetWipe(std::vector<uint8_t> mask, std::vector<uint8_t> side, int width, int height, int reach);
  const std::vector<uint8_t>& WipeShown() const { return wipeShown_; }  // where the old lines are wiped now (the mask's size; empty: nowhere)

 private:
  std::vector<uint8_t> wipeMask_, wipeSide_, wipeShown_;  // all the old lines; those wiped now (under what is drawn, or all)
  int wipeWidth_ = 0, wipeHeight_ = 0, wipeReach_ = 2;
  bool wipeNew_ = false;
  render::gfx::Texture wipe_;
  std::string unit_;
  std::vector<std::unique_ptr<PaintSheet>> sheets_;
  int at_[PaintSheet::Inks] = {-1, -1, -1, -1};  // each picture's sheet
  render::gfx::Texture own_[PaintSheet::Worn], worn_[PaintSheet::Worn], ink_[PaintSheet::Inks], above_[PaintSheet::Worn];
  render::gfx::Texture base_[PaintSheet::Worn];  // [finer] its own in the sheet's size, the old lines wiped (none where it is painted as it is)
  int levels_[PaintSheet::Worn] = {}, finer_[PaintSheet::Worn] = {1, 1, 1};
  render::gfx::Pipeline lay_, smaller_, fine_;
  UnitPaint drawn_;
};

}  // namespace maptool
