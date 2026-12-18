// The host's window through SDL3 (ui/third_party/SDL3): on Linux and Mac, and on Windows in test
// builds (MOHO64UI_SDL), so that this code runs somewhere it can be tried. It does what window.cpp's
// Win32 window does, and hands the interface the same events:
// - Keys: SDL's keys are made into the Windows key codes the Win32 window gets (by place on the
//   keyboard, as a US keyboard has them), then into the game's own codes (KeycodeMSWToMaui), so
//   key bindings mean the same everywhere. A key down nobody handled is followed by its character
//   (the system's text input, or for Enter, Backspace, Tab, Escape, Ctrl+letter and the keys
//   without a character, the one Windows makes); a handled key down swallows its character.
// - The mouse: moves, buttons (the second click of a double click as one), the wheel in Windows'
//   steps of 120; held (the camera's drag and turn): SDL's relative mode, the moves added up.
// - The pointer: the game's images as SDL colour cursors, kept by image as the Win32 window keeps
//   its cursors.
// - Showing a frame: the software target's pixels through an SDL renderer, made at the first
//   frame (a window the world's picture draws into itself is left alone).
#include "app/window.h"

#ifdef MOHO64UI_SDL
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/log.h"
#include "script/lua.hpp"
#include "user/keymap.h"

#ifdef __linux__
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <SDL3/SDL_metal.h>
#include <cstdlib>
#include <filesystem>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#endif

namespace moho::ui {
namespace {

SDL_Window* Sdl(void* window) { return static_cast<SDL_Window*>(window); }

// On a Mac, Cmd is the game's Ctrl (Chris, 2026-10-16: "that should be fine"): its key reaches the
// game as Ctrl's, and with it held the events say Ctrl, as Mac players expect of Ctrl-A, Ctrl-click
// and the control groups. The Mac's own Ctrl key stays Ctrl too. (MOHO64UI_CMD_AS_CTRL: the same
// in a Windows test build, to try it.)
#if defined(__APPLE__) || defined(MOHO64UI_CMD_AS_CTRL)
const bool kCmdIsCtrl = true;
#else
const bool kCmdIsCtrl = false;
#endif

bool VideoUp() {
  static int up = -1;
  if (up < 0) {
    up = SDL_InitSubSystem(SDL_INIT_VIDEO) ? 1 : 0;
    if (!up) Logf(LogLevel::Warning, "moho64ui: no window system (SDL: %s)", SDL_GetError());
#ifdef __APPLE__
    if (up && !Window::UsingMetal()) {
      // Ensure SDL3 and libvulkan can locate bundled MoltenVK and its ICD when launched from a .app bundle.
      std::vector<std::string> dirs;
      char buf[4096];
      uint32_t sz = sizeof(buf);
      if (_NSGetExecutablePath(buf, &sz) == 0) {
        std::error_code ec;
        auto p = std::filesystem::weakly_canonical(buf, ec);
        const std::string d = ec ? std::filesystem::path(buf).parent_path().string() : p.parent_path().string();
        if (!std::getenv("VK_DRIVER_FILES") && !std::getenv("VK_ICD_FILENAMES")) {
          const std::string icd = d + "/../Resources/vulkan/icd.d/MoltenVK_icd.json";
          if (std::filesystem::is_regular_file(icd, ec)) setenv("VK_DRIVER_FILES", icd.c_str(), 0);
        }
        dirs.push_back(d + "/../Frameworks");
        dirs.push_back(d);
      }
      // Load libvulkan.1.dylib before SDL3's default (which may pick libMoltenVK.dylib directly) so SDL3 and
      // render/gfx_vulkan.cpp never disagree on whether VkInstance is loader-wrapped or a raw MVKInstance*.
      if (const char* home = std::getenv("HOME"); home && *home)
        dirs.push_back(std::string(home) + "/Library/Application Support/FA Remastered/deps");
      dirs.push_back("/opt/homebrew/lib");
      dirs.push_back("/usr/local/lib");
      bool loaded = false;
      for (const char* name : {"libvulkan.1.dylib", "libvulkan.dylib", "libMoltenVK.dylib"}) {
        if (loaded) break;
        if (SDL_Vulkan_LoadLibrary((std::string("@rpath/") + name).c_str())) { loaded = true; break; }
        for (const std::string& d : dirs) {
          if (SDL_Vulkan_LoadLibrary((d + "/" + name).c_str())) { loaded = true; break; }
        }
        if (!loaded && SDL_Vulkan_LoadLibrary(name)) { loaded = true; break; }
      }
      if (!loaded) {
        SDL_ClearError();
        SDL_Vulkan_LoadLibrary(nullptr);
      }
    }
#endif
  }
  return up == 1;
}

// A key by its place on the keyboard as the Windows key code (virtual key) of the same place on a
// US keyboard; 0 for keys Windows has no code for.
int VirtualKeyOf(SDL_Scancode sc) {
  if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return 'A' + (sc - SDL_SCANCODE_A);
  if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return '1' + (sc - SDL_SCANCODE_1);
  if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return 112 + (sc - SDL_SCANCODE_F1);
  if (sc >= SDL_SCANCODE_F13 && sc <= SDL_SCANCODE_F24) return 124 + (sc - SDL_SCANCODE_F13);
  if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return 97 + (sc - SDL_SCANCODE_KP_1);
  switch (sc) {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_RETURN: return 13;
    case SDL_SCANCODE_KP_ENTER: return 13;
    case SDL_SCANCODE_ESCAPE: return 27;
    case SDL_SCANCODE_BACKSPACE: return 8;
    case SDL_SCANCODE_TAB: return 9;
    case SDL_SCANCODE_SPACE: return 32;
    case SDL_SCANCODE_MINUS: return 189;         // VK_OEM_MINUS
    case SDL_SCANCODE_EQUALS: return 187;        // VK_OEM_PLUS
    case SDL_SCANCODE_LEFTBRACKET: return 219;   // VK_OEM_4
    case SDL_SCANCODE_RIGHTBRACKET: return 221;  // VK_OEM_6
    case SDL_SCANCODE_BACKSLASH: return 220;     // VK_OEM_5
    case SDL_SCANCODE_NONUSHASH: return 220;
    case SDL_SCANCODE_SEMICOLON: return 186;     // VK_OEM_1
    case SDL_SCANCODE_APOSTROPHE: return 222;    // VK_OEM_7
    case SDL_SCANCODE_GRAVE: return 192;         // VK_OEM_3
    case SDL_SCANCODE_COMMA: return 188;         // VK_OEM_COMMA
    case SDL_SCANCODE_PERIOD: return 190;        // VK_OEM_PERIOD
    case SDL_SCANCODE_SLASH: return 191;         // VK_OEM_2
    case SDL_SCANCODE_NONUSBACKSLASH: return 226;  // VK_OEM_102
    case SDL_SCANCODE_CAPSLOCK: return 20;
    case SDL_SCANCODE_PRINTSCREEN: return 44;
    case SDL_SCANCODE_SCROLLLOCK: return 145;
    case SDL_SCANCODE_PAUSE: return 19;
    case SDL_SCANCODE_INSERT: return 45;
    case SDL_SCANCODE_HOME: return 36;
    case SDL_SCANCODE_PAGEUP: return 33;
    case SDL_SCANCODE_DELETE: return 46;
    case SDL_SCANCODE_END: return 35;
    case SDL_SCANCODE_PAGEDOWN: return 34;
    case SDL_SCANCODE_RIGHT: return 39;
    case SDL_SCANCODE_LEFT: return 37;
    case SDL_SCANCODE_DOWN: return 40;
    case SDL_SCANCODE_UP: return 38;
    case SDL_SCANCODE_NUMLOCKCLEAR: return 144;
    case SDL_SCANCODE_KP_DIVIDE: return 111;
    case SDL_SCANCODE_KP_MULTIPLY: return 106;
    case SDL_SCANCODE_KP_MINUS: return 109;
    case SDL_SCANCODE_KP_PLUS: return 107;
    case SDL_SCANCODE_KP_0: return 96;
    case SDL_SCANCODE_KP_PERIOD: return 110;
    case SDL_SCANCODE_APPLICATION: return 93;
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return 17;
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return 16;
    case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return 18;
    case SDL_SCANCODE_LGUI: return kCmdIsCtrl ? 17 : 91;
    case SDL_SCANCODE_RGUI: return kCmdIsCtrl ? 17 : 92;
    default: return 0;
  }
}

void Modifiers(UiEvent* e) {
  const SDL_Keymod m = SDL_GetModState();
  e->shift = (m & SDL_KMOD_SHIFT) != 0;
  e->ctrl = (m & SDL_KMOD_CTRL) != 0 || (kCmdIsCtrl && (m & SDL_KMOD_GUI) != 0);
  e->alt = (m & SDL_KMOD_ALT) != 0;
}

bool UseHighDensity() {
#ifdef __APPLE__
  return !std::getenv("MOHO64UI_NO_RETINA");
#else
  return false;
#endif
}

float PixelDensity(SDL_Window* w) {
  if (!w) return 1.0f;
  const float s = SDL_GetWindowPixelDensity(w);
  return s > 0.0f ? s : 1.0f;
}

float DisplayDensity(SDL_DisplayID id) {
  if (!UseHighDensity()) return 1.0f;
  const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(id ? id : SDL_GetPrimaryDisplay());
  return mode && mode->pixel_density > 0.0f ? mode->pixel_density : 1.0f;
}

int ToPoints(int pixels, float density) {
  return std::max(1, static_cast<int>(std::lround(static_cast<float>(pixels) / (density > 0.0f ? density : 1.0f))));
}

UiEvent MouseEvent(float x, float y, float scale = 1.0f) {
  UiEvent e;
  e.x = x * scale, e.y = y * scale;
  Modifiers(&e);
  const SDL_MouseButtonFlags b = SDL_GetMouseState(nullptr, nullptr);
  e.left = (b & SDL_BUTTON_LMASK) != 0;
  e.middle = (b & SDL_BUTTON_MMASK) != 0;
  e.right = (b & SDL_BUTTON_RMASK) != 0;
  return e;
}

UiEvent KeyEventOf(EventType type, int code, int raw) {
  UiEvent e;
  e.type = type;
  e.keyCode = code;
  e.rawKeyCode = raw;
  Modifiers(&e);
  return e;
}

// The characters of UTF-8 text, as the 16-bit ones Windows hands on (a character beyond 16 bits
// keeps its code).
std::vector<int> Characters(const char* s) {
  std::vector<int> out;
  for (size_t i = 0; s && s[i];) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    int cp = c;
    size_t n = 1;
    if ((c >> 5) == 6) cp = c & 0x1f, n = 2;
    else if ((c >> 4) == 14) cp = c & 0x0f, n = 3;
    else if ((c >> 3) == 30) cp = c & 0x07, n = 4;
    for (size_t k = 1; k < n && s[i + k]; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
    i += n;
    out.push_back(cp);
  }
  return out;
}

// The pointer the window shows now (none while it is hidden or held).
void ShowPointer(const Window& w) {
  if (void* p = w.pointer()) {
    SDL_SetCursor(static_cast<SDL_Cursor*>(p));
    SDL_ShowCursor();
  } else {
    SDL_HideCursor();
  }
}

// The display a screen of Window::Screens is (by a point just inside its top left: its place is in the desktop's
// units, its size in pixels, which differ on a Mac's sharp screens); 0 when none is.
SDL_DisplayID DisplayOf(const Window::Screen& s) {
  const SDL_Point p{s.x + 1, s.y + 1};
  return SDL_GetDisplayForPoint(&p);
}

}  // namespace

std::map<uint32_t, Window*>& SdlWindows();  // (below: the windows by their id)

Window::~Window() {
  if (sdl_) SdlWindows().erase(SDL_GetWindowID(Sdl(sdl_)));
  KeepMouseInside(false);
  for (auto& entry : pointers_)
    if (entry.second) SDL_DestroyCursor(static_cast<SDL_Cursor*>(entry.second));
  if (arrow_) SDL_DestroyCursor(static_cast<SDL_Cursor*>(arrow_));
  if (texture_) SDL_DestroyTexture(static_cast<SDL_Texture*>(texture_));
  if (renderer_) SDL_DestroyRenderer(static_cast<SDL_Renderer*>(renderer_));
#ifdef __APPLE__
  if (metalView_) SDL_Metal_DestroyView(static_cast<SDL_MetalView>(metalView_));
#endif
  if (sdl_) SDL_DestroyWindow(Sdl(sdl_));
}

bool Window::Create(int width, int height, const char* title, Callbacks cb, bool full, bool show, const Screen* on) {
  callbacks = std::move(cb);
  fullScreen = full;
  if (!VideoUp()) return false;
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
#ifndef _WIN32
  flags |= UsingMetal() ? SDL_WINDOW_METAL : SDL_WINDOW_VULKAN;
#endif
  if (UseHighDensity()) flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
  // (the screen's own mode: a window without a frame over it; on another screen than the main one, made there
  // first and then put in full screen, SDL taking the screen the window is on)
  const SDL_DisplayID display = full && on ? DisplayOf(*on) : 0;
  SDL_DisplayID envDisplay = 0;
  if (const char* v = std::getenv("MOHO64UI_DISPLAY"); v && *v) {
    const int idx = std::atoi(v) - 1;
    int count = 0;
    if (SDL_DisplayID* displays = SDL_GetDisplays(&count)) {
      if (idx >= 0 && idx < count) envDisplay = displays[idx];
      SDL_free(displays);
    }
  }
  const SDL_DisplayID targetDisplay = display ? display : envDisplay;
  if (full && !display) flags |= SDL_WINDOW_FULLSCREEN;
  if (!show) flags |= SDL_WINDOW_HIDDEN;
  if (noActivate || std::getenv("MOHO64UI_NO_FOCUS")) flags |= SDL_WINDOW_NOT_FOCUSABLE;  // ([head2] the second head's: the keyboard stays with the main window)
  const float initDensity = DisplayDensity(on ? DisplayOf(*on) : targetDisplay ? targetDisplay : SDL_GetPrimaryDisplay());
  SDL_Window* w = nullptr;
  if (targetDisplay && !full) {
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(targetDisplay));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(targetDisplay));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, ToPoints(width, initDensity));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, ToPoints(height, initDensity));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, static_cast<Sint64>(flags));
    w = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
  } else {
    w = SDL_CreateWindow(title, ToPoints(width, initDensity), ToPoints(height, initDensity), flags);
  }
  if (!w) {
    Logf(LogLevel::Warning, "moho64ui: the window did not open (SDL: %s)", SDL_GetError());
    return false;
  }
  sdl_ = w;
#ifdef __APPLE__
  if (UsingMetal()) {
    metalView_ = SDL_Metal_CreateView(w);
    if (!metalView_) Logf(LogLevel::Warning, "moho64ui: the window's Metal view was not made (SDL: %s)", SDL_GetError());
  }
#endif
  SdlWindows()[SDL_GetWindowID(w)] = this;
  // (ours, Chris 2026-11-13, as window.cpp: a framed window's smallest size, where it last stood, maximized. UNTESTED
  // on Linux and Mac: no such PC here.)
  if (minWidth > 0 && minHeight > 0) SDL_SetWindowMinimumSize(w, ToPoints(minWidth, initDensity), ToPoints(minHeight, initDensity));
  if (!full) {
    windowed_.width = width, windowed_.height = height;
    if (envDisplay) {
      SDL_SetWindowPosition(w, SDL_WINDOWPOS_CENTERED_DISPLAY(envDisplay), SDL_WINDOWPOS_CENTERED_DISPLAY(envDisplay));
    } else {
      if (windowed_.known && !noActivate) SDL_SetWindowPosition(w, windowed_.x, windowed_.y);
      if (windowed_.maximized && !noActivate) SDL_MaximizeWindow(w);
    }
  }
  if (display) {
    SDL_SetWindowPosition(w, SDL_WINDOWPOS_CENTERED_DISPLAY(display), SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    SDL_SetWindowFullscreenMode(w, nullptr);
    SDL_SetWindowFullscreen(w, true);
  }
#ifdef _WIN32
  // (The Windows test build: the renderer takes the HWND, as from the Win32 window.)
  hwnd_ = SDL_GetPointerProperty(SDL_GetWindowProperties(w), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
  hwnd_ = this;  // (the renderer asks it for its Vulkan surface: SurfaceExtensions, CreateSurface)
#endif
  arrow_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
  SDL_StartTextInput(w);
  ShowPointer(*this);
  return true;
}

std::vector<std::string> Window::SurfaceExtensions() const {
  std::vector<std::string> out;
  Uint32 count = 0;
  if (const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count))
    for (Uint32 i = 0; i < count; ++i) out.push_back(names[i]);
  return out;
}

uint64_t Window::CreateSurface(void* vkInstance) const {
  VkSurfaceKHR surface = 0;
  if (!sdl_ || !SDL_Vulkan_CreateSurface(Sdl(sdl_), static_cast<VkInstance>(vkInstance), nullptr, &surface)) {
    Logf(LogLevel::Warning, "moho64ui: the window's Vulkan surface was not made (SDL: %s)", SDL_GetError());
    return 0;
  }
  return reinterpret_cast<uint64_t>(surface);
}

bool Window::UsingMetal() {
#ifdef __APPLE__
  const char* b = std::getenv("MOHO64_BACKEND");
  return !(b && std::strcmp(b, "vulkan") == 0);
#else
  return false;
#endif
}

void* Window::MetalLayer() const {
#ifdef __APPLE__
  return metalView_ ? SDL_Metal_GetLayer(static_cast<SDL_MetalView>(metalView_)) : nullptr;
#else
  return nullptr;
#endif
}

void Window::Show() {
  if (sdl_) SDL_ShowWindow(Sdl(sdl_));
}

// (UNTESTED on Linux and Mac, as the rest of this file there: whether the title is drawn before the window's thread
// goes into a long call is the window system's.)
void Window::SetTitle(const std::string& title) {
  if (sdl_) SDL_SetWindowTitle(Sdl(sdl_), title.c_str());
}

bool Window::ScreenSize(int* width, int* height) {
  if (!VideoUp()) return false;
  const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
  if (!mode) return false;
  const float d = UseHighDensity() && mode->pixel_density > 0.0f ? mode->pixel_density : 1.0f;
  *width = static_cast<int>(std::lround(mode->w * d));
  *height = static_cast<int>(std::lround(mode->h * d));
  return *width > 0 && *height > 0;
}

std::vector<Window::Screen> Window::Screens() {
  std::vector<Screen> out;
  if (!VideoUp()) return out;
  const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
  int count = 0;
  SDL_DisplayID* displays = SDL_GetDisplays(&count);
  for (int i = 0; displays && i < count; ++i) {
    SDL_Rect r{};
    const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(displays[i]);
    if (!mode || !SDL_GetDisplayBounds(displays[i], &r)) continue;
    Screen s;
    s.x = r.x, s.y = r.y;
    const float d = UseHighDensity() && mode->pixel_density > 0.0f ? mode->pixel_density : 1.0f;
    s.width = static_cast<int>(std::lround(mode->w * d));
    s.height = static_cast<int>(std::lround(mode->h * d));  // (in pixels, as ScreenSize; the place in the desktop's own units)
    if (mode->refresh_rate > 1.0f) s.rate = static_cast<int>(std::lround(mode->refresh_rate));
    s.main = displays[i] == primary;
    out.push_back(s);
  }
  SDL_free(displays);
  // (the main screen first, the others in SDL's order)
  std::stable_partition(out.begin(), out.end(), [](const Screen& s) { return s.main; });
  return out;
}

int Window::RefreshRate() {
  if (!VideoUp()) return 60;
  const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
  return mode && mode->refresh_rate > 1.0f ? static_cast<int>(std::lround(mode->refresh_rate)) : 60;
}

size_t Window::ProcessMemory() {
#ifdef __linux__
  size_t pages = 0, resident = 0;
  if (std::FILE* f = std::fopen("/proc/self/statm", "r")) {
    if (std::fscanf(f, "%zu %zu", &pages, &resident) != 2) resident = 0;
    std::fclose(f);
  }
  return resident * static_cast<size_t>(sysconf(_SC_PAGESIZE));
#elif defined(__APPLE__)
  task_vm_info_data_t info{};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
    return static_cast<size_t>(info.phys_footprint);
  return 0;
#else
  return 0;
#endif
}

void Window::SetMode(bool full, int width, int height, const Screen* on) {
  if (!sdl_) return;
  SDL_Window* w = Sdl(sdl_);
  const SDL_DisplayID display = on ? DisplayOf(*on) : 0;
  if (full == fullScreen && full && (!display || display == SDL_GetDisplayForWindow(w))) return;
  if (full) {
    if (!fullScreen) NoteWindowed();  // (where it stands as a window, for the way back)
    if (display && display != SDL_GetDisplayForWindow(w)) {  // (to another screen: out of full screen, moved, back)
      if (fullScreen) SDL_SetWindowFullscreen(w, false);
      SDL_SetWindowPosition(w, SDL_WINDOWPOS_CENTERED_DISPLAY(display), SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    }
    fullScreen = true;
    SDL_SetWindowFullscreenMode(w, nullptr);  // (the desktop's mode: nothing switches)
    SDL_SetWindowFullscreen(w, true);
    KeepMouseInside(lockMouse && (SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS));
    return;
  }
  const bool wasFull = fullScreen;
  KeepMouseInside(false);
  fullScreen = false;
  if (wasFull) {
    SDL_SetWindowFullscreen(w, false);
    SDL_SyncWindow(w);
  }
  if (const char* v = std::getenv("MOHO64UI_DISPLAY"); v && *v) {
    const int idx = std::atoi(v) - 1;
    int count = 0;
    if (SDL_DisplayID* displays = SDL_GetDisplays(&count)) {
      if (idx >= 0 && idx < count)
        SDL_SetWindowPosition(w, SDL_WINDOWPOS_CENTERED_DISPLAY(displays[idx]), SDL_WINDOWPOS_CENTERED_DISPLAY(displays[idx]));
      SDL_free(displays);
    }
  } else if (windowed_.known) SDL_SetWindowPosition(w, windowed_.x, windowed_.y);
  else SDL_SetWindowPosition(w, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
  const float d = PixelDensity(w);
  const int pw = width > minWidth ? width : minWidth;
  const int ph = height > minHeight ? height : minHeight;
  SDL_SetWindowSize(w, ToPoints(pw, d), ToPoints(ph, d));
  if (wasFull && windowed_.maximized) SDL_MaximizeWindow(w);
}

// (As window.cpp's: the framed window's corner, inside size and whether maximized, as it last was one.)
void Window::NoteWindowed() {
  if (!sdl_ || fullScreen) return;
  SDL_Window* w = Sdl(sdl_);
  const SDL_WindowFlags flags = SDL_GetWindowFlags(w);
  if (flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN)) return;
  windowed_.maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
  if (windowed_.maximized) return;
  int x = 0, y = 0, width = 0, height = 0;
  SDL_GetWindowPosition(w, &x, &y);
  SDL_GetWindowSizeInPixels(w, &width, &height);  // (in pixels; SetMode converts back to points)
  if (width <= 0 || height <= 0) return;
  windowed_.known = true;
  windowed_.x = x, windowed_.y = y, windowed_.width = width, windowed_.height = height;
}

void Window::RememberPlace(bool corner, int x, int y, bool maximized) {
  windowed_.maximized = maximized;
  if (!corner) return;
  windowed_.known = true;
  windowed_.x = x, windowed_.y = y;
}

// (The game's exe is a Windows program file: its icon is read by Windows' own calls, window.cpp. Here: none.)
bool Window::SetIconFromExe(const std::string&) { return false; }

void Window::ClientSize(int* width, int* height) const {
  *width = *height = 0;
  if (sdl_) SDL_GetWindowSizeInPixels(Sdl(sdl_), width, height);
}

void Window::Middle(int* x, int* y) const {
  int left = 0, top = 0, w = 0, h = 0;
  if (sdl_) SDL_GetWindowPosition(Sdl(sdl_), &left, &top), SDL_GetWindowSize(Sdl(sdl_), &w, &h);
  *x = left + w / 2, *y = top + h / 2;
}

int Window::ScreenIndex() const {
  if (!sdl_ || !VideoUp()) return -1;
  const SDL_DisplayID cur = SDL_GetDisplayForWindow(Sdl(sdl_));
  if (!cur) return -1;
  const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
  int count = 0;
  SDL_DisplayID* displays = SDL_GetDisplays(&count);
  if (!displays || count <= 0) return -1;
  std::vector<SDL_DisplayID> ordered;
  ordered.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    SDL_Rect r{};
    if (SDL_GetDesktopDisplayMode(displays[i]) && SDL_GetDisplayBounds(displays[i], &r)) ordered.push_back(displays[i]);
  }
  SDL_free(displays);
  std::stable_partition(ordered.begin(), ordered.end(), [primary](SDL_DisplayID id) { return id == primary; });
  for (size_t i = 0; i < ordered.size(); ++i)
    if (ordered[i] == cur) return static_cast<int>(i);
  return -1;
}

void Window::LockMouse(bool lock) {
  if (lock == lockMouse) return;
  lockMouse = lock;
  if (fullScreen && sdl_) KeepMouseInside(lock && (SDL_GetWindowFlags(Sdl(sdl_)) & SDL_WINDOW_INPUT_FOCUS));
}

void Window::KeepMouseInside(bool keep) {
  // ([head2] SDL holds the mouse in one window: with the other head's window beside it the mouse is left free, so that
  // it can go over to head 1. UNTESTED.)
  if (sdl_) SDL_SetWindowMouseGrab(Sdl(sdl_), keep && !partner);
}

bool Window::InFront() const {
  auto focused = [](void* w) { return w && (SDL_GetWindowFlags(Sdl(w)) & SDL_WINDOW_INPUT_FOCUS) != 0; };
  return focused(sdl_) || (partner && focused(partner->sdl_));
}

bool Window::SetPointer(const uint32_t* pixels, int width, int height, int hotX, int hotY) {
  SDL_Cursor* made = nullptr;
  const std::pair<const uint32_t*, int> key{pixels, hotX * 4096 + hotY};
  auto known = pointers_.find(key);
  if (known != pointers_.end()) {
    made = static_cast<SDL_Cursor*>(known->second);
  } else if (pixels && width > 0 && height > 0) {
    // (0xAARRGGBB, rows from the top: SDL's ARGB8888)
    SDL_Surface* image = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_ARGB8888, const_cast<uint32_t*>(pixels), width * 4);
    if (image) {
      made = SDL_CreateColorCursor(image, std::clamp(hotX, 0, width - 1), std::clamp(hotY, 0, height - 1));
      SDL_DestroySurface(image);
    }
  }
  if (pixels && known == pointers_.end()) pointers_[key] = made;
  pointer_ = made;
  ShowPointer(*this);
  return made != nullptr || !pixels;
}

void Window::HidePointer(bool hidden) {
  if (hidden == pointerHidden_) return;
  pointerHidden_ = hidden;
  SetPointer(nullptr, 0, 0, 0, 0);  // (drops the image: the host sets it again when it is shown)
}

// Where the system can be asked (Mac, X11, Windows) it is: SDL's own place of the mouse is from the events it has seen,
// 0,0 before the first. Elsewhere (Wayland tells a program nothing of the pointer outside its events) SDL's own, once a
// window of ours has the mouse; before that: not known.
bool Window::PointerPlace(UiEvent* e) const {
  if (!sdl_ || holding_) return false;
  SDL_Window* w = Sdl(sdl_);
  float x = 0, y = 0;
  const char* name = SDL_GetCurrentVideoDriver();
  const std::string driver = name ? name : "";
  if (driver == "cocoa" || driver == "x11" || driver == "windows") {
    int left = 0, top = 0;
    // (a window of ours in front: else another program's may lie over it)
    if (!SDL_GetKeyboardFocus() || !SDL_GetWindowPosition(w, &left, &top)) return false;
    SDL_GetGlobalMouseState(&x, &y);
    x -= static_cast<float>(left), y -= static_cast<float>(top);
  } else {
    if (SDL_GetMouseFocus() != w) return false;
    SDL_GetMouseState(&x, &y);
  }
  int width = 0, height = 0;
  if (!SDL_GetWindowSize(w, &width, &height) || x < 0 || y < 0 || x >= static_cast<float>(width) || y >= static_cast<float>(height)) return false;
  *e = MouseEvent(x, y, PixelDensity(w));
  return true;
}

void Window::HoldPointer(bool hold) {
  if (hold == holding_ || !sdl_) return;
  SDL_Window* w = Sdl(sdl_);
  if (hold) {
    float x = 0, y = 0;
    SDL_GetMouseState(&x, &y);
    holdX_ = static_cast<int>(x), holdY_ = static_cast<int>(y);
    holding_ = true;
    SDL_SetWindowRelativeMouseMode(w, true);  // (the pointer stays and is hidden; moves come as steps)
  } else {
    holding_ = false;
    SDL_SetWindowRelativeMouseMode(w, false);
    SDL_WarpMouseInWindow(w, static_cast<float>(holdX_), static_cast<float>(holdY_));
  }
  ShowPointer(*this);
}

// (Win32's: a move's step while held. SDL hands the steps themselves: Pump.)
bool Window::HeldMove(int, int, float*, float*) { return false; }

// [head2] SDL's windows by their id: each event goes to the Window it names (the second head's window has its own
// callbacks, head 1); an event that names none, or a window not ours, to the window pumping. UNTESTED (no Linux / Mac
// here, and the Windows test build has not been run with two windows).
std::map<uint32_t, Window*>& SdlWindows() {
  static std::map<uint32_t, Window*> windows;
  return windows;
}

namespace {
uint32_t WindowIdOf(const SDL_Event& ev) {
  switch (ev.type) {
    case SDL_EVENT_MOUSE_MOTION: return ev.motion.windowID;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: return ev.button.windowID;
    case SDL_EVENT_MOUSE_WHEEL: return ev.wheel.windowID;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: return ev.key.windowID;
    case SDL_EVENT_TEXT_INPUT: return ev.text.windowID;
    default: return ev.type >= SDL_EVENT_WINDOW_FIRST && ev.type <= SDL_EVENT_WINDOW_LAST ? ev.window.windowID : 0;
  }
}
}  // namespace

bool Window::Pump() {
  SDL_Event ev;
  while (SDL_PollEvent(&ev)) {
    Window* to = this;
    if (const uint32_t id = WindowIdOf(ev)) {
      auto found = SdlWindows().find(id);
      if (found != SdlWindows().end()) to = found->second;
    }
    Window& w = *to;
    auto key = [&](const UiEvent& e) { return w.callbacks.key ? w.callbacks.key(e) : false; };
    switch (ev.type) {
      case SDL_EVENT_QUIT:
        closed = true;
        break;
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED:  // (the second head's window closes with the program, not by itself)
        if (!w.noActivate) closed = true;
        break;
      case SDL_EVENT_MOUSE_MOTION: {
        const float scale = PixelDensity(Sdl(w.sdl_));
        UiEvent e = MouseEvent(ev.motion.x, ev.motion.y, scale);
        if (w.holding_) {
          w.AtHeldPlace(&e);
          e.x *= scale, e.y *= scale;
          e.stepX = ev.motion.xrel * scale, e.stepY = ev.motion.yrel * scale;
        }
        if (w.callbacks.mouseMove) w.callbacks.mouseMove(e);
        break;
      }
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
      case SDL_EVENT_MOUSE_BUTTON_UP: {
        const bool pressed = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        const float scale = PixelDensity(Sdl(w.sdl_));
        UiEvent e = MouseEvent(ev.button.x, ev.button.y, scale);
        if (w.holding_) {
          w.AtHeldPlace(&e);
          e.x *= scale, e.y *= scale;
        }
        e.left = ev.button.button == SDL_BUTTON_LEFT;  // for a button event: the button it is about
        e.middle = ev.button.button == SDL_BUTTON_MIDDLE;
        e.right = ev.button.button == SDL_BUTTON_RIGHT;
        // Mouse buttons 4 and 5: keys (Windows' codes 5 and 6, the game's "XButton1" / "XButton2"), as window.cpp.
        if (ev.button.button == SDL_BUTTON_X1 || ev.button.button == SDL_BUTTON_X2) {
          const int vk = ev.button.button == SDL_BUTTON_X1 ? 5 : 6;
          key(KeyEventOf(pressed ? EventType::KeyDown : EventType::KeyUp, vk, vk));
          break;
        }
        if (!e.left && !e.middle && !e.right) break;
        const SDL_MouseButtonFlags held = SDL_GetMouseState(nullptr, nullptr) & (SDL_BUTTON_LMASK | SDL_BUTTON_MMASK | SDL_BUTTON_RMASK);
        SDL_CaptureMouse(pressed || held != 0);
        if (w.callbacks.mouseButton) w.callbacks.mouseButton(e, pressed, pressed && ev.button.clicks == 2);
        break;
      }
      case SDL_EVENT_MOUSE_WHEEL: {
        const float scale = PixelDensity(Sdl(w.sdl_));
        UiEvent e = MouseEvent(ev.wheel.mouse_x, ev.wheel.mouse_y, scale);
        if (w.holding_) {
          w.AtHeldPlace(&e);
          e.x *= scale, e.y *= scale;
        }
        const float y = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
        e.wheelRotation = static_cast<int>(std::lround(y * 120.0f));  // away from the user is positive
        e.wheelDelta = 120;                                           // one notch, as Windows'
        if (e.wheelRotation && w.callbacks.mouseWheel) w.callbacks.mouseWheel(e);
        break;
      }
      case SDL_EVENT_KEY_DOWN: {
        const int vk = VirtualKeyOf(ev.key.scancode);
        if (!vk) break;
        // Alt+Enter: the other mode (Callbacks::toggleFullScreen); not a key for the game, and not again while held.
        if (vk == 13 && (ev.key.mod & SDL_KMOD_ALT) && w.callbacks.toggleFullScreen) {
          if (!ev.key.repeat) w.callbacks.toggleFullScreen();
          break;
        }
        const int code = KeycodeMSWToMaui(vk);
        UiEvent down = KeyEventOf(EventType::KeyDown, code ? code : vk, vk);
        down.repeat = ev.key.repeat;
        w.keyDownHandled = key(down);
        if (w.keyDownHandled) break;
        // The characters Windows makes of a key itself (the system's text input brings the others).
        const bool ownCharacter = code == 127 || (code >= 312 && code <= 325) || (code >= 342 && code <= 365);
        if (ownCharacter) key(KeyEventOf(EventType::Char, code, vk));
        else if (vk == 8 || vk == 9 || vk == 13 || vk == 27) key(KeyEventOf(EventType::Char, vk, vk));
        else if (down.ctrl && vk >= 'A' && vk <= 'Z') key(KeyEventOf(EventType::Char, vk - 'A' + 1, vk));
        break;
      }
      case SDL_EVENT_KEY_UP: {
        const int vk = VirtualKeyOf(ev.key.scancode);
        if (!vk) break;
        const int code = KeycodeMSWToMaui(vk);
        key(KeyEventOf(EventType::KeyUp, code ? code : vk, vk));
        break;
      }
      case SDL_EVENT_TEXT_INPUT:
        if (w.keyDownHandled) {  // its key down was handled: the character is swallowed
          w.keyDownHandled = false;
          break;
        }
        for (int ch : Characters(ev.text.text)) key(KeyEventOf(EventType::Char, ch, ch));
        break;
      case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        w.NoteWindowed();
        if (w.callbacks.resized && ev.window.data1 > 0 && ev.window.data2 > 0) w.callbacks.resized(ev.window.data1, ev.window.data2);
        break;
      case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
        w.fullScreen = true;
        w.KeepMouseInside(w.lockMouse && (SDL_GetWindowFlags(Sdl(w.sdl_)) & SDL_WINDOW_INPUT_FOCUS));
        break;
      case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
        w.fullScreen = false;
        w.KeepMouseInside(false);
        break;
      case SDL_EVENT_WINDOW_MOVED:
      case SDL_EVENT_WINDOW_MAXIMIZED:
      case SDL_EVENT_WINDOW_RESTORED:
        w.NoteWindowed();
        break;
      case SDL_EVENT_WINDOW_FOCUS_GAINED:  // in front: the mouse stays inside a full screen (if the player locks it)
        if (w.fullScreen) w.KeepMouseInside(w.lockMouse);
        if (w.callbacks.focus) w.callbacks.focus(true);
        break;
      case SDL_EVENT_WINDOW_FOCUS_LOST:
        w.KeepMouseInside(false);
        if (w.callbacks.focus) w.callbacks.focus(false);  // (the keys held: input.h WindowFocus)
        break;
      default:
        break;
    }
  }
  return !closed;
}

void Window::Present(const SoftwareTarget& target) {
  if (!sdl_) return;
  if (!renderer_) {
    renderer_ = SDL_CreateRenderer(Sdl(sdl_), nullptr);
    if (!renderer_) {
      Logf(LogLevel::Warning, "moho64ui: nothing to show the window's pictures with (SDL: %s)", SDL_GetError());
      return;
    }
  }
  SDL_Renderer* r = static_cast<SDL_Renderer*>(renderer_);
  const int w = target.Width(), h = target.Height();
  if (!texture_ || textureW_ != w || textureH_ != h) {
    if (texture_) SDL_DestroyTexture(static_cast<SDL_Texture*>(texture_));
    // (The target's pixels are 0x00RRGGBB, as the Win32 window shows them: the alpha is not looked at.)
    texture_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    textureW_ = w, textureH_ = h;
    if (texture_) SDL_SetTextureScaleMode(static_cast<SDL_Texture*>(texture_), SDL_SCALEMODE_NEAREST);
  }
  if (!texture_) return;
  SDL_Texture* t = static_cast<SDL_Texture*>(texture_);
  SDL_UpdateTexture(t, nullptr, target.pixels().data(), w * 4);
  SDL_RenderTexture(r, t, nullptr, nullptr);
  SDL_RenderPresent(r);
}

// --- For tests: events put into SDL's own queue, so that they come through Pump as the system's
// would (the translation to the interface's keys, characters, clicks and wheel steps is what they
// try). SDL builds only.
// moho64ui_SdlKey(scancode [, "down" | "up"]): SDL's key by its scancode, both halves without the
// second argument. moho64ui_SdlMods(names): the modifiers held from now on ("Ctrl", "Shift Alt",
// "" for none; "Cmd" a Mac's Cmd, Windows' Windows key). moho64ui_SdlText(text): typed text, as the system's text input brings it.
// moho64ui_SdlMouse(kind, x, y [, button or notches [, clicks]]): "move", "down", "up" (button 1
// left, 2 middle, 3 right; clicks 2 for a double click's second), "wheel" (notches, away is
// positive).
namespace {
int l_SdlKey(lua_State* L) {
  const int sc = static_cast<int>(luaL_checknumber(L, 1));
  const std::string half = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
  for (int down = 1; down >= 0; --down) {
    if ((down && half == "up") || (!down && half == "down")) continue;
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = static_cast<SDL_Scancode>(sc);
    ev.key.key = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(sc), SDL_GetModState(), false);
    ev.key.mod = SDL_GetModState();
    ev.key.down = down != 0;
    SDL_PushEvent(&ev);
  }
  return 0;
}
int l_SdlMods(lua_State* L) {
  const std::string names = luaL_checkstring(L, 1);
  SDL_Keymod m = SDL_KMOD_NONE;
  if (names.find("Ctrl") != std::string::npos) m |= SDL_KMOD_LCTRL;
  if (names.find("Shift") != std::string::npos) m |= SDL_KMOD_LSHIFT;
  if (names.find("Alt") != std::string::npos) m |= SDL_KMOD_LALT;
  if (names.find("Cmd") != std::string::npos) m |= SDL_KMOD_LGUI;
  SDL_SetModState(m);
  return 0;
}
int l_SdlText(lua_State* L) {
  static std::vector<std::string> kept;  // (the event points at its text until Pump has read it)
  if (kept.size() > 64) kept.erase(kept.begin(), kept.begin() + 32);
  kept.push_back(luaL_checkstring(L, 1));
  SDL_Event ev{};
  ev.type = SDL_EVENT_TEXT_INPUT;
  ev.text.text = kept.back().c_str();
  SDL_PushEvent(&ev);
  return 0;
}
int l_SdlMouse(lua_State* L) {
  const std::string kind = luaL_checkstring(L, 1);
  const float x = static_cast<float>(luaL_checknumber(L, 2)), y = static_cast<float>(luaL_checknumber(L, 3));
  SDL_Event ev{};
  if (kind == "move") {
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.x = x, ev.motion.y = y;
  } else if (kind == "down" || kind == "up") {
    ev.type = kind == "down" ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = static_cast<Uint8>(luaL_optnumber(L, 4, 1));
    ev.button.down = kind == "down";
    ev.button.clicks = static_cast<Uint8>(luaL_optnumber(L, 5, 1));
    ev.button.x = x, ev.button.y = y;
  } else if (kind == "wheel") {
    ev.type = SDL_EVENT_MOUSE_WHEEL;
    ev.wheel.y = static_cast<float>(luaL_optnumber(L, 4, 1));
    ev.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
    ev.wheel.mouse_x = x, ev.wheel.mouse_y = y;
  } else {
    return luaL_error(L, "moho64ui_SdlMouse: no such kind '%s'", kind.c_str());
  }
  SDL_PushEvent(&ev);
  return 0;
}
}  // namespace

void RegisterWindowTestBindings(lua_State* L) {
  lua_register(L, "moho64ui_SdlKey", l_SdlKey);
  lua_register(L, "moho64ui_SdlMods", l_SdlMods);
  lua_pushboolean(L, kCmdIsCtrl);
  lua_setglobal(L, "moho64ui_SdlCmdIsCtrl");  // (whether this build takes Cmd as Ctrl)
  lua_register(L, "moho64ui_SdlText", l_SdlText);
  lua_register(L, "moho64ui_SdlMouse", l_SdlMouse);
}

}  // namespace moho::ui

#endif  // MOHO64UI_SDL
