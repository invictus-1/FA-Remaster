// Takumi's look in one place: the six themes and every size (the drawing: visuals' MAP_TOOLS_SPEC.md, "THE LOOK"). A theme is
// nine colours; the layout never changes. Sizes are the drawing's pixels at 1920 x 1080, times Scale().
#pragma once
#include "imgui.h"

namespace takumi {

struct Theme {
  const char* id;
  const char* name;
  ImU32 panel;     // a panel's ground, a little of the map showing through
  ImU32 text;
  ImU32 quiet;     // labels, hints, what is not chosen
  ImU32 accent;    // sliders, switches, Save
  ImU32 soft;      // behind what is chosen
  ImU32 chosen;    // the text and icon of what is chosen
  ImU32 onAccent;  // text on the accent
  ImU32 ink;       // laid thinly over the panel: fields, tracks, hover
  ImU32 line;      // the panels' edges
  bool light;      // (knobs get a thin dark edge)
};

constexpr ImU32 Rgb(unsigned rgb, float alpha = 1) {
  return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, static_cast<int>(alpha * 255 + 0.5f));
}

inline constexpr Theme kThemes[] = {
    {"midnight", "Midnight", Rgb(0x14171b, 0.95f), Rgb(0xeef1f4), Rgb(0x98a1ab), Rgb(0x4d94ff), Rgb(0x4d94ff, 0.18f), Rgb(0xa9ccff), Rgb(0x06101f), Rgb(0xffffff), Rgb(0xffffff, 0.08f), false},
    {"daylight", "Daylight", Rgb(0xf7f8fa, 0.96f), Rgb(0x171b20), Rgb(0x59636e), Rgb(0x1f6fe5), Rgb(0x1f6fe5, 0.13f), Rgb(0x1559bd), Rgb(0xffffff), Rgb(0x101822), Rgb(0x101822, 0.13f), true},
    {"steel", "Steel", Rgb(0x1c2733, 0.95f), Rgb(0xeaf1f8), Rgb(0x9cb0c4), Rgb(0xffc53d), Rgb(0xffc53d, 0.17f), Rgb(0xffd980), Rgb(0x1c1400), Rgb(0xc8e0ff), Rgb(0xc8e0ff, 0.11f), false},
    {"crimson", "Crimson", Rgb(0x120d0e, 0.96f), Rgb(0xf5ecec), Rgb(0xa99595), Rgb(0xf0413e), Rgb(0xf0413e, 0.19f), Rgb(0xffaaa6), Rgb(0x1d0202), Rgb(0xffe2e0), Rgb(0xff9c98, 0.13f), false},
    {"jade", "Jade", Rgb(0x0f1a18, 0.95f), Rgb(0xecf5f1), Rgb(0x93aaa2), Rgb(0x3fd6a0), Rgb(0x3fd6a0, 0.17f), Rgb(0x9cf0d0), Rgb(0x02170f), Rgb(0xd6fff0), Rgb(0xb8ffe2, 0.11f), false},
    {"amber", "Amber", Rgb(0x17131f, 0.95f), Rgb(0xf3eff8), Rgb(0xa79fb6), Rgb(0xe8a94a), Rgb(0xe8a94a, 0.17f), Rgb(0xffd699), Rgb(0x1a0f00), Rgb(0xecdeff), Rgb(0xe2ccff, 0.11f), false},
};
inline constexpr int kThemeCount = static_cast<int>(sizeof kThemes / sizeof kThemes[0]);

// Never a theme's: what must read the same in all of them (and never by its colour alone).
inline constexpr ImU32 kWarn = Rgb(0xff6a55);
inline constexpr ImU32 kGood = Rgb(0x54d38a);

// Sizes, in the drawing's pixels
inline constexpr float kEdge = 16;          // the panels' distance from the window's edge
inline constexpr float kRound = 12;         // a panel's corners
inline constexpr float kRoundInside = 8;    // what lies in a panel
inline constexpr float kTopHeight = 44;
inline constexpr float kRailTop = 76, kRailWidth = 68, kToolHeight = 56;
inline constexpr float kSideWidth = 312, kSidePad = 18;
inline constexpr float kMapSize = 196;
inline constexpr float kSkyHeight = 52;
inline constexpr float kText = 13, kTitle = 17, kSmall = 12, kTiny = 11;

}  // namespace takumi
