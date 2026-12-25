// wait_notice.cpp - see wait_notice.h (ours).
#include "app/wait_notice.h"

#include <algorithm>

#if defined(_WIN32) && !defined(MOHO64UI_SDL)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(MOHO64UI_SDL)
#include <SDL3/SDL.h>
#endif

namespace moho::ui {

#if defined(_WIN32) && !defined(MOHO64UI_SDL)

struct WaitNotice::State {
  HWND window = nullptr;
  HFONT font = nullptr;
  std::wstring line[2];
  float share = 0;
  int unit = 96;  // the screen's dots an inch
  int shown = -1;
};

namespace {

constexpr wchar_t kClass[] = L"FA Remastered notice";

std::wstring Wide(const std::string& s) {
  std::wstring w(s.size() + 1, L'\0');
  w.resize(static_cast<size_t>(std::max(1, MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), static_cast<int>(w.size()))) - 1));
  return w;
}

struct Seen {
  const std::wstring* line;
  HFONT font;
  const float* share;
  const int* unit;
};

LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM a, LPARAM b) {
  if (m == WM_CREATE) SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams));
  if (m == WM_CLOSE) return 0;  // (it goes when the work is done)
  if (m == WM_ERASEBKGND) return 1;
  if (m != WM_PAINT) return DefWindowProcW(w, m, a, b);
  const auto* seen = reinterpret_cast<const Seen*>(GetWindowLongPtrW(w, GWLP_USERDATA));
  PAINTSTRUCT p;
  HDC screen = BeginPaint(w, &p);
  RECT r;
  GetClientRect(w, &r);
  HDC dc = CreateCompatibleDC(screen);  // (drawn aside and shown whole: no flicker)
  HBITMAP bits = CreateCompatibleBitmap(screen, r.right, r.bottom);
  HGDIOBJ oldBits = SelectObject(dc, bits);
  const auto fill = [&](RECT to, COLORREF c) {
    HBRUSH brush = CreateSolidBrush(c);
    FillRect(dc, &to, brush);
    DeleteObject(brush);
  };
  fill(r, RGB(16, 20, 26));
  if (seen) {
    const auto px = [&](int n) { return MulDiv(n, *seen->unit, 96); };
    HGDIOBJ oldFont = SelectObject(dc, seen->font);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < 2; ++i) {
      RECT line{px(24), px(20 + 26 * i), r.right - px(24), px(46 + 26 * i)};
      SetTextColor(dc, i ? RGB(150, 165, 180) : RGB(225, 235, 245));
      DrawTextW(dc, seen->line[i].c_str(), -1, &line, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    RECT bar{px(24), px(86), r.right - px(24), px(94)};
    fill(bar, RGB(40, 48, 58));
    bar.right = bar.left + static_cast<LONG>(static_cast<float>(bar.right - bar.left) * *seen->share);
    fill(bar, RGB(86, 170, 220));
    SelectObject(dc, oldFont);
  }
  BitBlt(screen, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldBits);
  DeleteObject(bits);
  DeleteDC(dc);
  EndPaint(w, &p);
  return 0;
}

Seen g_seen;  // (one notice at a time)

}  // namespace

WaitNotice::WaitNotice(const std::string& title, const std::string& line1, const std::string& line2) : s_(new State) {
  SetProcessDPIAware();  // (as Window::Create does: before the first window, else it no longer counts)
  HINSTANCE self = GetModuleHandleW(nullptr);
  WNDCLASSEXW c{};
  c.cbSize = sizeof c, c.lpfnWndProc = Proc, c.hInstance = self, c.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32514)), c.lpszClassName = kClass;
  RegisterClassExW(&c);
  HDC screen = GetDC(nullptr);
  s_->unit = std::max(96, GetDeviceCaps(screen, LOGPIXELSY));
  ReleaseDC(nullptr, screen);
  s_->line[0] = Wide(line1), s_->line[1] = Wide(line2);
  s_->font = CreateFontW(-MulDiv(16, s_->unit, 96), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  g_seen = {s_->line, s_->font, &s_->share, &s_->unit};
  const DWORD style = WS_POPUP | WS_CAPTION;
  RECT r{0, 0, MulDiv(560, s_->unit, 96), MulDiv(118, s_->unit, 96)};
  AdjustWindowRect(&r, style, FALSE);
  const int w = r.right - r.left, h = r.bottom - r.top;
  s_->window = CreateWindowExW(WS_EX_APPWINDOW, kClass, Wide(title).c_str(), style, (GetSystemMetrics(SM_CXSCREEN) - w) / 2,
                               (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, nullptr, nullptr, self, &g_seen);
  // (not by ShowWindow: the first call of a program obeys "start minimized", which is meant for the game's window)
  if (s_->window) SetWindowPos(s_->window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW), SetForegroundWindow(s_->window);
  Share(0);
}

WaitNotice::~WaitNotice() {
  if (s_->window) DestroyWindow(s_->window);
  if (s_->font) DeleteObject(s_->font);
  UnregisterClassW(kClass, GetModuleHandleW(nullptr));
  delete s_;
}

void WaitNotice::Share(float share) {
  if (!s_->window) return;
  s_->share = std::clamp(share, 0.0f, 1.0f);
  if (const int now = static_cast<int>(s_->share * 500); now != s_->shown) s_->shown = now, InvalidateRect(s_->window, nullptr, FALSE);
  MSG m;
  while (PeekMessageW(&m, s_->window, 0, 0, PM_REMOVE)) TranslateMessage(&m), DispatchMessageW(&m);
}

#elif defined(MOHO64UI_SDL)

struct WaitNotice::State {
  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  std::string line[2];
  bool video = false;
};

WaitNotice::WaitNotice(const std::string& title, const std::string& line1, const std::string& line2) : s_(new State) {
  s_->line[0] = line1, s_->line[1] = line2;
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");  // (as window_sdl.cpp does before the same call)
  SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
  s_->video = SDL_InitSubSystem(SDL_INIT_VIDEO);
  if (s_->video && !SDL_CreateWindowAndRenderer(title.c_str(), 640, 118, 0, &s_->window, &s_->renderer)) s_->window = nullptr, s_->renderer = nullptr;
  Share(0);
}

WaitNotice::~WaitNotice() {
  if (s_->renderer) SDL_DestroyRenderer(s_->renderer);
  if (s_->window) SDL_DestroyWindow(s_->window);
  if (s_->video) SDL_QuitSubSystem(SDL_INIT_VIDEO);
  delete s_;
}

void WaitNotice::Share(float share) {
  if (!s_->renderer) return;
  SDL_PumpEvents();
  SDL_SetRenderDrawColor(s_->renderer, 16, 20, 26, 255), SDL_RenderClear(s_->renderer);
  SDL_SetRenderDrawColor(s_->renderer, 225, 235, 245, 255), SDL_RenderDebugText(s_->renderer, 24, 26, s_->line[0].c_str());
  SDL_SetRenderDrawColor(s_->renderer, 150, 165, 180, 255), SDL_RenderDebugText(s_->renderer, 24, 50, s_->line[1].c_str());
  SDL_FRect bar{24, 84, 592, 8};
  SDL_SetRenderDrawColor(s_->renderer, 40, 48, 58, 255), SDL_RenderFillRect(s_->renderer, &bar);
  bar.w *= std::clamp(share, 0.0f, 1.0f);
  SDL_SetRenderDrawColor(s_->renderer, 86, 170, 220, 255), SDL_RenderFillRect(s_->renderer, &bar);
  SDL_RenderPresent(s_->renderer);
}

#else

struct WaitNotice::State {};
WaitNotice::WaitNotice(const std::string&, const std::string&, const std::string&) {}
WaitNotice::~WaitNotice() {}
void WaitNotice::Share(float) {}

#endif

namespace {
std::unique_ptr<WaitNotice> g_kept;
}
void WaitNotice::Keep(std::unique_ptr<WaitNotice> notice) {
#if defined(_WIN32) && !defined(MOHO64UI_SDL)
  g_kept = std::move(notice);
#else
  notice.reset();  // (SDL tells of all windows in one queue: gone before the game's own is made)
#endif
}
void WaitNotice::LetGo() { g_kept.reset(); }

}  // namespace moho::ui
