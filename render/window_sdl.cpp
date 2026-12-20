// The viewer's window through SDL3 (window.h), on Linux: what window_win32.cpp is on Windows. Built into the viewer only
// (render/build.py gives MOHO64_VIEWER_SDL there); in the game's program this file is empty, as its window is the
// interface's own (ui/app/window_sdl.cpp).
// - The size asked for is the picture's size in pixels: no high pixel density is asked for, so that a picture has the same
//   size whatever the desktop's scaling.
// - The renderer takes the window's Vulkan surface from SDL (window_show.h), so X11 and Wayland are SDL's choice. A hidden
//   first window goes to X11 first, as Wayland knows no window that is never shown (the first window's choice holds for the
//   program); SDL_VIDEO_DRIVER in the environment goes before both.
#include "window.h"

#if defined(MOHO64_VIEWER_SDL)
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cmath>
#include <cstdio>
#include <map>
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

int TranslateKey(SDL_Keycode k) {
  if (k >= SDLK_A && k <= SDLK_Z) return 'A' + static_cast<int>(k - SDLK_A);
  if (k >= SDLK_0 && k <= SDLK_9) return '0' + static_cast<int>(k - SDLK_0);
  if (k >= SDLK_F1 && k <= SDLK_F12) return kKeyF1 + static_cast<int>(k - SDLK_F1);
  switch (k) {
    case SDLK_ESCAPE: return kKeyEscape;
    case SDLK_SPACE: return kKeySpace;
    case SDLK_RETURN: case SDLK_KP_ENTER: return kKeyEnter;
    case SDLK_TAB: return kKeyTab;
    case SDLK_BACKSPACE: return kKeyBackspace;
    case SDLK_LEFT: return kKeyLeft;
    case SDLK_RIGHT: return kKeyRight;
    case SDLK_UP: return kKeyUp;
    case SDLK_DOWN: return kKeyDown;
    case SDLK_LSHIFT: case SDLK_RSHIFT: return kKeyShift;
    case SDLK_LCTRL: case SDLK_RCTRL: return kKeyControl;
    case SDLK_LALT: case SDLK_RALT: return kKeyAlt;
    case SDLK_HOME: return kKeyHome;
    case SDLK_END: return kKeyEnd;
    case SDLK_PAGEUP: return kKeyPageUp;
    case SDLK_PAGEDOWN: return kKeyPageDown;
    case SDLK_INSERT: return kKeyInsert;
    case SDLK_DELETE: return kKeyDelete;
    case SDLK_PLUS: case SDLK_EQUALS: case SDLK_KP_PLUS: return kKeyPlus;
    case SDLK_MINUS: case SDLK_KP_MINUS: return kKeyMinus;
    default: return kKeyNone;
  }
}

class SdlWindow;
std::map<SDL_WindowID, SdlWindow*>& Windows() {  // (every open window: one Pump empties the queue of them all, as Windows' does)
  static std::map<SDL_WindowID, SdlWindow*> all;
  return all;
}

bool VideoUp(bool hidden, std::string* error) {
  if (SDL_WasInit(SDL_INIT_VIDEO)) return true;
  // (Ctrl+C and kill end the program as they do without SDL: an automatic run does not ask whether its window was closed)
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");  // (a closed window closes itself alone, as on Windows)
  if (hidden) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");  // (the environment's SDL_VIDEO_DRIVER stands above a hint)
  if (SDL_InitSubSystem(SDL_INIT_VIDEO)) return true;
  if (error) *error = std::string("no window system (SDL: ") + SDL_GetError() + ")";
  return false;
}

class SdlWindow final : public Window {
 public:
  ~SdlWindow() override {
    if (!window_) return;
    Windows().erase(SDL_GetWindowID(window_));
    SDL_DestroyWindow(window_);
  }

  bool Init(const char* title, int width, int height, std::string* error, bool background, bool hidden) {
    if (!VideoUp(hidden, error)) return false;
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, background ? "0" : "1");
    window_ = SDL_CreateWindow(title, width, height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | (hidden ? SDL_WINDOW_HIDDEN : 0));
    if (!window_) {
      if (error) *error = std::string("SDL: ") + SDL_GetError();
      return false;
    }
    Windows()[SDL_GetWindowID(window_)] = this;
    if (!hidden) SDL_SyncWindow(window_);  // (the desktop may give another size than asked: known before the swap chain is made)
    ReadSize();
    if (width_ != width || height_ != height)
      printf("render: the window is %dx%d, not %dx%d as asked (the desktop's choice)\n", width_, height_, width, height);
    return true;
  }

  bool Pump(std::vector<InputEvent>* events) override {
    events_ = events;
    for (SDL_Event e; SDL_PollEvent(&e);) {
      // (SDL_EVENT_QUIT: the session ends; it names no window)
      if (e.type == SDL_EVENT_QUIT) {
        for (auto& w : Windows()) w.second->closed_ = true;
        continue;
      }
      SDL_Window* of = SDL_GetWindowFromEvent(&e);
      const auto at = of ? Windows().find(SDL_GetWindowID(of)) : Windows().end();
      if (at != Windows().end()) at->second->Handle(e);
    }
    events_ = nullptr;
    return !closed_;
  }
  void* Handle() const override { return nullptr; }  // (SDL's window is nobody's to draw into: CreateSurface)
  std::vector<std::string> SurfaceExtensions() const override {
    std::vector<std::string> out;
    Uint32 count = 0;
    if (const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count)) out.assign(names, names + count);
    return out;
  }
  uint64_t CreateSurface(void* vkInstance) const override {
    VkSurfaceKHR surface{};
    if (SDL_Vulkan_CreateSurface(window_, static_cast<VkInstance>(vkInstance), nullptr, &surface)) return reinterpret_cast<uint64_t>(surface);
    fprintf(stderr, "render: the window's Vulkan surface was not made (SDL: %s)\n", SDL_GetError());
    return 0;
  }
  int Width() const override { return minimized_ ? 0 : width_; }
  int Height() const override { return minimized_ ? 0 : height_; }
  bool KeyDown(int key) const override { return key > 0 && key < kKeyCount && keys_[key]; }
  bool MouseDown(int button) const override { return button >= 0 && button < 3 && buttons_[button]; }
  void MousePosition(int* x, int* y) const override {
    *x = mouseX_;
    *y = mouseY_;
  }
  void SetTitle(const std::string& title) override { SDL_SetWindowTitle(window_, title.c_str()); }

 private:
  void ReadSize() {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window_, &w, &h)) width_ = w, height_ = h;
  }
  void Mouse(float x, float y) {  // (SDL's window units to pixels: the same without high pixel density)
    const float d = SDL_GetWindowPixelDensity(window_);
    mouseX_ = static_cast<int>(std::floor(x * (d > 0 ? d : 1)));
    mouseY_ = static_cast<int>(std::floor(y * (d > 0 ? d : 1)));
  }
  void Push(InputEvent e) {
    e.x = mouseX_;
    e.y = mouseY_;
    if (events_) events_->push_back(e);
  }

  void Handle(const SDL_Event& e) {
    switch (e.type) {
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED: closed_ = true; break;
      case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: ReadSize(); break;
      case SDL_EVENT_WINDOW_MINIMIZED: minimized_ = true; break;
      case SDL_EVENT_WINDOW_RESTORED: case SDL_EVENT_WINDOW_MAXIMIZED:
        minimized_ = false;
        ReadSize();
        break;
      case SDL_EVENT_WINDOW_FOCUS_LOST:
        for (bool& k : keys_) k = false;
        for (bool& b : buttons_) b = false;
        break;
      case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
        if (const int key = TranslateKey(e.key.key)) {
          keys_[key] = e.key.down;
          InputEvent in{e.key.down ? InputEvent::KeyDown : InputEvent::KeyUp};
          in.key = key;
          Push(in);
        }
        break;
      case SDL_EVENT_MOUSE_MOTION:
        Mouse(e.motion.x, e.motion.y);
        Push(InputEvent{InputEvent::MouseMove});
        break;
      case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: {
        const int button = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : e.button.button == SDL_BUTTON_MIDDLE ? 2 : -1;
        if (button < 0) break;
        Mouse(e.button.x, e.button.y);
        buttons_[button] = e.button.down;  // (held, the mouse stays this window's: SDL captures it by itself)
        InputEvent in{e.button.down ? InputEvent::MouseDown : InputEvent::MouseUp};
        in.key = button;
        Push(in);
        break;
      }
      case SDL_EVENT_MOUSE_WHEEL: {
        InputEvent in{InputEvent::Wheel};
        in.wheel = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
        Push(in);
        break;
      }
      default: break;
    }
  }

  SDL_Window* window_ = nullptr;
  int width_ = 0, height_ = 0;
  int mouseX_ = 0, mouseY_ = 0;
  bool closed_ = false, minimized_ = false;
  bool keys_[kKeyCount] = {};
  bool buttons_[3] = {};
  std::vector<InputEvent>* events_ = nullptr;
};

}  // namespace

std::unique_ptr<Window> Window::Create(const char* title, int width, int height, std::string* error, bool background, bool hidden) {
  auto w = std::make_unique<SdlWindow>();
  if (!w->Init(title, width, height, error, background, hidden)) return nullptr;
  return w;
}

void ShowMessage(const char* title, const std::string& text) {  // [nodxc] (window.h; made without a window or a video driver of ours)
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title ? title : "", text.c_str(), nullptr);
}

}  // namespace render
#endif  // MOHO64_VIEWER_SDL
