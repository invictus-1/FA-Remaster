// The viewer's windows (window.h) given to what draws into them: on Windows by their HWND, elsewhere by the Vulkan surface
// the window makes itself (window_sdl.cpp). The window must outlive what it is given to.
#pragma once
#include "gfx.h"
#include "window.h"
#include "world_picture.h"

namespace render {

inline void ShowIn(const Window& w, gfx::DeviceDesc* dd) {
#if defined(_WIN32)
  dd->window = w.Handle();
#else
  dd->windowSystem = gfx::DeviceDesc::WindowSystem::Host;
  dd->hostExtensions = w.SurfaceExtensions();
  dd->hostSurface = [&w](void* instance) { return w.CreateSurface(instance); };
#endif
}

inline void ShowIn(const Window& w, WorldPicture* p) {
#if defined(_WIN32)
  p->UseWindow(w.Handle());
#else
  p->UseHostSurface(w.SurfaceExtensions(), [&w](void* instance) { return w.CreateSurface(instance); }, w.Width(), w.Height());
#endif
}

inline bool ShowSecondIn(const Window& w, WorldPicture* p) {
#if defined(_WIN32)
  return p->UseSecondWindow(w.Handle(), w.Width(), w.Height());
#else
  return p->UseSecondHostSurface([&w](void* instance) { return w.CreateSurface(instance); }, w.Width(), w.Height());
#endif
}

}  // namespace render
