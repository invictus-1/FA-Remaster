// The window and its input, behind a small platform-neutral interface (window_win32.cpp for Windows,
// window_sdl.cpp for Linux; window_show.h gives a window to what draws into it).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace render {

// Letters and digits are their upper-case ASCII code; the rest are named here.
enum Key : int {
  kKeyNone = 0,
  kKeyEscape = 256, kKeySpace, kKeyEnter, kKeyTab, kKeyBackspace,
  kKeyLeft, kKeyRight, kKeyUp, kKeyDown,
  kKeyShift, kKeyControl, kKeyAlt,
  kKeyHome, kKeyEnd, kKeyPageUp, kKeyPageDown, kKeyInsert, kKeyDelete,
  kKeyF1, kKeyF2, kKeyF3, kKeyF4, kKeyF5, kKeyF6, kKeyF7, kKeyF8, kKeyF9, kKeyF10, kKeyF11, kKeyF12,
  kKeyPlus, kKeyMinus,
  kKeyCount
};

struct InputEvent {
  enum Type { KeyDown, KeyUp, MouseDown, MouseUp, MouseMove, Wheel } type;
  int key = 0;      // KeyDown / KeyUp: a Key; MouseDown / MouseUp: 0 left, 1 right, 2 middle
  int x = 0, y = 0; // pointer position in client pixels
  float wheel = 0;  // Wheel: notches, positive away from the user
};

class Window {
 public:
  // `background`: shown without taking the keyboard from the program in use (automatic runs).
  // `hidden`: never shown at all (a device needs a window even when its pictures are only read back).
  static std::unique_ptr<Window> Create(const char* title, int width, int height, std::string* error, bool background = false,
                                        bool hidden = false);
  virtual ~Window() = default;

  // Handles the pending messages and fills `events`. False once the window was closed.
  virtual bool Pump(std::vector<InputEvent>* events) = 0;
  virtual void* Handle() const = 0;  // HWND (Windows; null elsewhere)
  // Elsewhere: the Vulkan instance extensions the window needs, and its surface made for the VkInstance given (a VkSurfaceKHR
  // as 64 bits; 0: it could not), as gfx::DeviceDesc's hostExtensions and hostSurface.
  virtual std::vector<std::string> SurfaceExtensions() const { return {}; }
  virtual uint64_t CreateSurface(void* /*vkInstance*/) const { return 0; }
  virtual int Width() const = 0;     // client area in pixels (0 while minimized)
  virtual int Height() const = 0;
  virtual bool KeyDown(int key) const = 0;
  virtual bool MouseDown(int button) const = 0;
  virtual void MousePosition(int* x, int* y) const = 0;
  virtual void SetTitle(const std::string& title) = 0;
};

// [nodxc] A message the person at the machine must see before the program ends, where it has no window of its own to
// say it in (the shader compiler missing: before any window is made): the system's own dialog with the text and one
// button; returns when it is closed. For runs a person watches only: an automatic run says it on stderr and ends.
void ShowMessage(const char* title, const std::string& text);

}  // namespace render
