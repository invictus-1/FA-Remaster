// Takumi's controls: drawn after the drawing (style.h), on Dear ImGui's windows and input. Sizes given here are the drawing's
// pixels; S() makes them the window's.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "imgui.h"
#include "style.h"

namespace takumi {

struct Look {  // one for the program
  const Theme* theme = &kThemes[0];
  float scale = 1;
  ImFont* text = nullptr;
  ImFont* bold = nullptr;
};
extern Look look;

inline float S(float v) { return v * look.scale; }
ImU32 Ink(float alpha);                       // the theme's ink, that thin
ImU32 Faded(ImU32 colour, float alpha);       // its alpha times this

// The controls of the picture being made, by name, for the tests (test_script.h). Kept only where `controls` is set.
struct Control {
  std::string heading, name;  // what stands over it ("": nothing), its own label
  ImVec2 from, to;            // its box; a slider's is its track's
  ImGuiID window = 0;
  bool enabled = true, slider = false, bySquare = false;
  float value = 0, low = 0, high = 1;  // a slider's
};
extern std::vector<Control>* controls;
void Known(const char* name);  // the item just made, where it is none of these controls
void KnownAt(const char* kind, size_t number, ImVec2 at);  // a place to take hold of, "dot 1", "dot 2", ...

enum Align { kLeft, kMiddle, kRight };
ImVec2 TextSize(const std::string& text, float size, bool bold = false);
// On a draw list, its middle height at `at`.y; `most`: no wider (cut with three dots).
void PutText(ImDrawList* list, ImVec2 at, const std::string& text, float size, ImU32 colour, bool bold = false, Align align = kLeft, float most = 0);
void PutIcon(ImDrawList* list, ImVec2 middle, const char* icon, float size, ImU32 colour);

// A floating panel. height 0: as high as what is in it, at most `most`, then it scrolls. `pivot` as ImGui's.
bool BeginPanel(const char* id, ImVec2 at, float width, float height = 0, float pad = 0, ImVec2 pivot = {0, 0}, float most = 0);
void EndPanel();

void Title(const char* text, const char* hint);
void Heading(const char* text);
void Hint(const char* text);       // quiet, over several lines
void Gap(float pixels);
void Tip(const std::string& text);  // for the control just made, after a moment

struct ButtonLook {
  const char* icon = nullptr;
  bool primary = false, on = false, enabled = true;
  float width = 0, height = 32;  // width 0: as wide as it needs; below 0: all there is
};
bool Button(const char* label, ButtonLook how = {});
bool IconButton(const char* id, const char* icon, const std::string& tip, bool enabled = true, bool on = false, float size = 32);
bool ToolButton(const char* label, const char* icon, bool on, bool enabled);
bool ShapeButton(const char* label, const char* icon, bool on, float width);
// Several words side by side, one chosen. True when that changed.
bool Choice(const char* id, const char* const* words, int count, int* chosen);
bool SwitchCard(const char* title, const char* hint, bool* on);

struct SliderLook {
  const char* unit = "";
  float as = 1;         // shown times this (a share as percent: 100)
  int digits = 0;
  bool bySquare = false;  // finer at the low end
  ImU32 from = 0, to = 0;  // a track in colours
  float plain = 0;      // a double click sets this
  bool grey = false;    // no accent colour
};
struct Slid {
  bool changed = false, done = false;  // done: let go of, or set at once
};
Slid Slider(const char* label, float* value, float low, float high, const SliderLook& how);
// The track alone, `width` pixels of the drawing wide.
Slid Track(const char* id, float* value, float low, float high, float width, const SliderLook& how);
// A colour that others are multiplied by (1, 1, 1: as it is): a swatch, and its three parts when opened.
Slid Tint(const char* label, float* rgb);
// A colour as it should look (the first below 0: none chosen, its own): a swatch, and a picker when opened, which starts at `first`.
Slid Colour(const char* label, float* rgb, const float* first, const char* unset = "Own");

// A small picture with a word under it. 0: an empty place. twoLines: room for a long name.
bool Tile(const char* id, const std::string& label, ImTextureID picture, bool on, float width, bool twoLines = false);
bool Search(const char* id, char* text, size_t size, const char* empty, bool glass = true);  // glass: the icon; false: a plain field
bool Row(const char* id, const std::string& text, const std::string& small, bool on);  // of a list

}  // namespace takumi
