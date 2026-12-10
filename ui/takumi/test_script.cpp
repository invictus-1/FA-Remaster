// (test_script.h)
#include "test_script.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "../../render/maptool/map_commands.h"
#include "../../render/world_picture.h"
#include "imgui.h"

namespace takumi {

void TestScript::Read() {
  const char* file = std::getenv("MOHO64MAP_SCRIPT");
  if (!file || !*file) return;
  messages_ = std::string(file) == "messages";
  if (messages_) return;
  std::ifstream in(file);
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty() && line[0] != '#') lines_.push_back(line);
  }
  running_ = true;
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  start_ = last_ = lastClock_ = now.QuadPart;
}

void TestScript::Step(render::WorldPicture* picture, maptool::MapCommands* commands) {
  ImGuiIO& io = ImGui::GetIO();
  io.AddFocusEvent(true);
  LARGE_INTEGER now, hz;
  QueryPerformanceCounter(&now), QueryPerformanceFrequency(&hz);
  const int64_t frame = now.QuadPart - last_;
  if (start_) longest_ = std::max(longest_, frame), ++frames_;
  last_ = now.QuadPart;
  if (awake_) PostMessageA(static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw), WM_NULL, 0, 0);  // (ends the main loop's wait)
  const auto ms = [&hz](int64_t ticks) { return static_cast<double>(ticks) * 1000.0 / static_cast<double>(hz.QuadPart); };
  if (!file_.empty() && !pixels_.empty()) {
    const int w = static_cast<int>(io.DisplaySize.x), h = static_cast<int>(io.DisplaySize.y);
    std::FILE* f = pixels_.size() == static_cast<size_t>(w) * static_cast<size_t>(h) * 4 ? std::fopen(file_.c_str(), "wb") : nullptr;
    if (f) {
      std::vector<uint8_t> rgb;
      rgb.reserve(pixels_.size() / 4 * 3);
      for (size_t i = 0; i < pixels_.size(); i += 4) rgb.insert(rgb.end(), {pixels_[i], pixels_[i + 1], pixels_[i + 2]});
      std::fprintf(f, "P6\n%d %d\n255\n", w, h);
      std::fwrite(rgb.data(), 1, rgb.size(), f);
      std::fclose(f);
      std::printf("takumi test: %s\n", file_.c_str());
    } else {
      std::printf("takumi test: no picture %s (%zu bytes for %d x %d)\n", file_.c_str(), pixels_.size(), w, h);
    }
    file_.clear();
  }
  if (tap_) {
    if (tap_ == 1) io.AddMouseButtonEvent(0, true), tap_ = 2;
    else if (tap_ == 2) io.AddMouseButtonEvent(0, false), tap_ = 3, tapUp_ = now.QuadPart, tapFirst_ = tapLongest_ = 0, tapFrames_ = 0, tapIdle_ = false;
    else {  // (this step is the start of the frame after: the one before has been drawn)
      ++tapFrames_;
      tapLongest_ = std::max(tapLongest_, frame);
      if (!tapFirst_) tapFirst_ = now.QuadPart;
      // (a panel may send its command a frame or two after the click: three quiet pictures at least)
      if (tapIdle_ && !commands->Busy() && tapFrames_ >= 4) {
        std::printf("takumi test: tap: {\"label\":\"%s\",\"first\":%.1f,\"done\":%.1f,\"frames\":%d,\"longest\":%.1f}\n", tapLabel_.c_str(), ms(tapFirst_ - tapUp_), ms(now.QuadPart - tapUp_), tapFrames_, ms(tapLongest_));
        std::fflush(stdout);
        tap_ = 0, wait_ = 20;
      }
      tapIdle_ = !commands->Busy();
    }
  } else if (moves_ > 0) {
    x_ += (toX_ - x_) / static_cast<float>(moves_), y_ += (toY_ - y_) / static_cast<float>(moves_);
    if (--moves_ == 0) wait_ = 2;
  } else if (wait_ > 0) {
    if (--wait_ == 0 && quiet_) {
      if (commands->Busy()) wait_ = 5;
      else quiet_ = false;
    }
  }
  while (moves_ == 0 && wait_ == 0 && tap_ == 0 && file_.empty() && !lines_.empty()) {
    const std::string whole = lines_.front();
    std::istringstream in(whole);
    lines_.pop_front();
    std::string what;
    in >> what;
    if (what == "wait") {
      in >> wait_;
    } else if (what == "clock") {  // (the frame counted is the one before this step; frames: since the last clock)
      std::string label;
      std::getline(in >> std::ws, label);
      FILETIME ft;
      GetSystemTimePreciseAsFileTime(&ft);
      const long long wall = static_cast<long long>(((static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 10000 - 11644473600000ULL);  // (Unix ms, to line up with samples taken outside)
      std::printf("takumi test: clock: {\"label\":\"%s\",\"wall\":%lld,\"ms\":%.1f,\"since\":%.1f,\"frames\":%lld,\"longest\":%.2f,\"mean\":%.2f}\n", label.c_str(), wall, ms(now.QuadPart - start_),
                  ms(now.QuadPart - lastClock_), static_cast<long long>(frames_), ms(longest_), frames_ ? ms(now.QuadPart - lastClock_) / static_cast<double>(frames_) : 0.0);
      std::fflush(stdout);
      lastClock_ = now.QuadPart, frames_ = 0, longest_ = 0;
    } else if (what == "ready") {
      wait_ = 5, quiet_ = true;
    } else if (what == "move") {
      in >> x_ >> y_;
      wait_ = 2;
    } else if (what == "down" || what == "up") {
      io.AddMousePosEvent(x_, y_);
      io.AddMouseButtonEvent(0, what == "down");
      wait_ = 2;
    } else if (what == "awake") {
      int on = 0;
      in >> on;
      awake_ = on != 0;
    } else if (what == "tap") {
      in >> x_ >> y_;
      std::getline(in >> std::ws, tapLabel_);
      tap_ = 1;
    } else if (what == "click") {
      in >> x_ >> y_;
      lines_.insert(lines_.begin(), {"wait 3", "down", "up", "wait 2"});
    } else if (what == "twice") {  // (a double click, however slow the frames)
      std::string at;
      std::getline(in, at);
      io.MouseDoubleClickTime = 5;
      lines_.insert(lines_.begin(), {"click" + at, "down", "up", "once"});
    } else if (what == "once") {
      io.MouseDoubleClickTime = 0.3f;
    } else if (what == "middle" || what == "right") {
      int on = 0;
      in >> on;
      io.AddMousePosEvent(x_, y_);
      io.AddMouseButtonEvent(what == "right" ? 1 : 2, on != 0);
    } else if (what == "drag") {
      in >> toX_ >> toY_ >> moves_;
    } else if (what == "shift") {
      int on = 0;
      in >> on;
      io.AddKeyEvent(ImGuiMod_Shift, on != 0);
    } else if (what == "type") {
      io.AddInputCharactersUTF8(whole.size() > 5 ? whole.c_str() + 5 : "");
      wait_ = 3;
    } else if (what == "key") {
      char k = 'z';
      in >> k;
      const ImGuiKey key = static_cast<ImGuiKey>(ImGuiKey_A + (k - 'a'));
      for (const bool on : {true, false}) io.AddKeyEvent(ImGuiMod_Ctrl, on), io.AddKeyEvent(key, on);
      wait_ = 6;
    } else if (what == "press") {
      std::string k;
      in >> k;
      const ImGuiKey key = k == "delete" ? ImGuiKey_Delete : k == "enter" ? ImGuiKey_Enter : k == "space" ? ImGuiKey_Space : k == "b" ? ImGuiKey_B : ImGuiKey_Escape;
      for (const bool on : {true, false}) io.AddKeyEvent(key, on);
      wait_ = 6;
    } else if (what == "wheel") {
      float by = 0;
      in >> by;
      io.AddMouseWheelEvent(0, by);
      wait_ = 3;
    } else if (what == "shot") {
      in >> file_;
      pixels_.clear();
      picture->CaptureNextWindowFrame(&pixels_);
    } else if (what == "do") {
      std::string name, values, why;
      in >> name;
      std::getline(in, values);
      render::JsonValue v;
      render::ReadJson(values.empty() ? "{}" : values, &v, &why);
      commands->Run(name, v, [name](bool ok, const std::string& json) {
        std::printf("takumi test: %s%s: %.6000s\n", name.c_str(), ok ? "" : " failed", json.c_str());
      });
      wait_ = 5, quiet_ = true;
    } else if (what == "say") {
      std::printf("takumi test: %s | undo %d redo %d unsaved %d | %.0f frames a second\n", whole.c_str() + 4, commands->UndoSteps(), commands->RedoSteps(), commands->Unsaved() ? 1 : 0, static_cast<double>(io.Framerate));
    } else if (what == "close") {
      PostMessageW(static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw), WM_CLOSE, 0, 0);
      wait_ = 5;
    } else if (what == "quit") {
      commands->Run("quit", render::JsonValue(), [](bool, const std::string&) {});
      wait_ = 1000;
    } else {
      std::printf("takumi test: unknown step %s\n", whole.c_str());
    }
  }
  io.AddMousePosEvent(x_, y_);
}

}  // namespace takumi
