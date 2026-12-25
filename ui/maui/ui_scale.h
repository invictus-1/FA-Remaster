// The size of the interface (without FAF, whose scripts scale themselves): the game's own windows and panels are laid
// out in fixed pixels, tiny on a 4K screen. Here a head's root frame is made smaller than its window by a factor and
// everything drawn is made larger by it: the scripts lay out, and hear the mouse, in units of the interface; the window,
// the world's picture and the graphics card know pixels only. The two meet in four places: the drawing
// (UiManager::Render's scaled target, with the letters made at their real size: DrawString), the window's mouse events
// (RunWindow), the world's picture (GameSession's WorldSource) and the menu's background (Backdrop).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace moho::ui {

struct HeadScale {
  float x = 1, y = 1;  // pixels per unit (apart by less than a unit over the window: whole units fill the window exactly)
  bool on() const { return x != 1 || y != 1; }
};

// What the player asked for: 1, 1.25 ... ; 0: by the window's height (AutoInterfaceScale).
inline float& InterfaceScaleAsked() {
  // (MOHO64UI_INTERFACE_SCALE: percent, for tests, also with FAF's files; the option without FAF sets another)
  static float asked = [] {
    const char* v = std::getenv("MOHO64UI_INTERFACE_SCALE");
    const double percent = v ? std::atof(v) : 100;
    return !(percent > 0) ? 0.0f : static_cast<float>(std::clamp(percent, 100.0, 300.0) / 100.0);
  }();
  return asked;
}
inline HeadScale* HeadScales() {
  static HeadScale heads[2];
  return heads;
}
inline const HeadScale& ScaleOfHead(int head) { return HeadScales()[head == 1 ? 1 : 0]; }

inline float AutoInterfaceScale(int height) { return height >= 2100 ? 1.5f : height >= 1400 ? 1.25f : 1.0f; }

// The root frame's size in units for a window of this size; notes the head's scale. Never fewer units than the game's
// smallest screen (1024 x 768; the lobby is as tall as that): a smaller scale then.
inline void TakeHeadSize(int head, int width, int height, int* unitsW, int* unitsH) {
  float s = InterfaceScaleAsked() > 0 ? InterfaceScaleAsked() : AutoInterfaceScale(height);
  s = std::min({s, static_cast<float>(width) / 1024.0f, static_cast<float>(height) / 768.0f, 3.0f});
  if (!(s > 1.01f)) s = 1;
  *unitsW = s == 1 ? width : static_cast<int>(std::lround(static_cast<float>(width) / s));
  *unitsH = s == 1 ? height : static_cast<int>(std::lround(static_cast<float>(height) / s));
  if (head < 0 || head > 1) return;
  HeadScale& h = HeadScales()[head];
  h = HeadScale{};
  if (s != 1) h.x = static_cast<float>(width) / static_cast<float>(*unitsW), h.y = static_cast<float>(height) / static_cast<float>(*unitsH);
}

// A place or a length of the interface in whole pixels.
inline int ToPixels(float units, float scale) { return static_cast<int>(std::lround(units * scale)); }
// The pixels between two whole places of the interface: what a picture laid there is made with, so that it ends where
// its neighbour begins.
inline int PixelSpan(int at, int length, float scale) {
  return scale == 1 ? length : ToPixels(static_cast<float>(at + length), scale) - ToPixels(static_cast<float>(at), scale);
}

}  // namespace moho::ui
