// (test_script.h)
#include "test_script.h"

#include <windows.h>
// (after it)
#include <psapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "../../render/maptool/map_commands.h"
#include "../../render/world_picture.h"
#include "imgui.h"
#include "imgui_internal.h"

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
  controls = &book_;
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  start_ = last_ = lastClock_ = now.QuadPart;
}

const Control* TestScript::Find(const std::string& name, bool slider) const {
  if (name.ends_with("*"))  // (the last whose name begins so)
    for (size_t i = seen_.size(); i-- > 0;)
      if (seen_[i].name.starts_with(name.substr(0, name.size() - 1))) return &seen_[i];
  for (const Control& c : seen_)
    if (c.name == name || (!c.heading.empty() && c.heading + "/" + c.name == name))
      if (c.slider || !slider) return &c;
  return nullptr;
}
bool TestScript::Reach(const std::string& name, float share, bool slider) {
  const Control* c = Find(name, slider);
  if (!c) return true;
  if (ImGuiWindow* window = ImGui::FindWindowByID(c->window)) {
    const float middle = (c->from.y + c->to.y) / 2, half = std::min((c->to.y - c->from.y) / 2, window->InnerRect.GetHeight() / 3);
    const float by = middle + half > window->InnerRect.Max.y || middle - half < window->InnerRect.Min.y ? middle - window->InnerRect.GetCenter().y : 0;
    const float to = std::clamp(window->Scroll.y + by, 0.0f, window->ScrollMax.y);
    if (std::abs(to - window->Scroll.y) > 1) return ImGui::SetScrollY(window, to), false;
  }
  x_ = c->from.x + (c->to.x - c->from.x) * share, y_ = (c->from.y + c->to.y) / 2;
  return true;
}

void TestScript::Step(render::WorldPicture* picture, maptool::MapCommands* commands) {
  ImGuiIO& io = ImGui::GetIO();
  io.AddFocusEvent(true);
  seen_.swap(book_), book_.clear();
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
      PROCESS_MEMORY_COUNTERS_EX memory{};
      K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof memory);
      std::printf("takumi test: clock: {\"label\":\"%s\",\"wall\":%lld,\"ms\":%.1f,\"since\":%.1f,\"frames\":%lld,\"longest\":%.2f,\"mean\":%.2f,\"private_mb\":%.0f,\"working_mb\":%.0f}\n", label.c_str(), wall, ms(now.QuadPart - start_),
                  ms(now.QuadPart - lastClock_), static_cast<long long>(frames_), ms(longest_), frames_ ? ms(now.QuadPart - lastClock_) / static_cast<double>(frames_) : 0.0, static_cast<double>(memory.PrivateUsage) / 1048576, static_cast<double>(memory.WorkingSetSize) / 1048576);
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
    } else if (what == "hit" || what == "at" || what == "pair" || what == "slide" || what == "pull") {
      float share = 0.5f, to = 0.5f;
      int frames = 0;
      if (what == "slide" || what == "pull" || what == "at") in >> share;
      if (what == "pull") in >> to >> frames;
      std::string name;
      std::getline(in >> std::ws, name);
      const bool slider = what == "slide" || what == "pull";
      const Control* c = Find(name, slider);
      if (!c || !c->enabled || (slider && !c->slider)) {
        std::printf("takumi test: %s: %s {\"name\":\"%s\"}\n", what.c_str(), !c ? "not there" : !c->enabled ? "off" : "no slider", name.c_str());
        continue;
      }
      if (!Reach(name, share, slider)) {  // (looked at again when it is in view)
        lines_.push_front(whole);
        wait_ = 3;
        continue;
      }
      if (what == "hit" || what == "at") lines_.insert(lines_.begin(), {"wait 3", "down", "up", "wait 12", "ready"});
      else if (what == "pair") lines_.insert(lines_.begin(), {"twice " + std::to_string(x_) + " " + std::to_string(y_), "wait 12", "ready"});
      else {
        slid_ = {name, c->value, c->value, c->value, commands->UndoPlace()};
        const std::string there = std::to_string(c->from.x + (c->to.x - c->from.x) * to) + " " + std::to_string(y_) + " " + std::to_string(std::max(frames, 1));
        lines_.insert(lines_.begin(), {"wait 3", "down"});
        auto at = lines_.begin() + 2;
        if (what == "pull") at = lines_.insert(at, "drag " + there) + 1;
        lines_.insert(at, {"wait 3", "slid set", "up", "wait 14", "ready", "wait 4", "slid after", "wait 8", "ready", "wait 4", "slid back"});
      }
    } else if (what == "over" || what == "haul") {
      float dx = 0, dy = 0;
      int frames = 1;
      if (what == "haul") in >> dx >> dy >> frames;
      std::string name;
      std::getline(in >> std::ws, name);
      const Control* c = Find(name);
      if (!c) {
        std::printf("takumi test: %s: not there {\"name\":\"%s\"}\n", what.c_str(), name.c_str());
        continue;
      }
      x_ = (c->from.x + c->to.x) / 2, y_ = (c->from.y + c->to.y) / 2;
      wait_ = 4;
      if (what == "haul") lines_.insert(lines_.begin(), {"down", "wait 3", "drag " + std::to_string(x_ + dx) + " " + std::to_string(y_ + dy) + " " + std::to_string(std::max(frames, 1)), "wait 4", "up", "wait 14", "ready"});
    } else if (what == "slid") {  // (the rest of slide and pull)
      in >> what;
      const Control* c = Find(slid_.name, true);
      const float now = c ? c->value : std::nanf("");
      if (what == "set") slid_.set = now;
      else if (what == "after") {
        slid_.after = now;
        slid_.undo = commands->UndoPlace() - slid_.undo;
        if (slid_.undo > 0) lines_.push_front("hit ##undo");
      } else {
        std::printf("takumi test: slid: {\"name\":\"%s\",\"before\":%.5g,\"set\":%.5g,\"after\":%.5g,\"steps\":%d,\"back\":%.5g}\n", slid_.name.c_str(), static_cast<double>(slid_.before), static_cast<double>(slid_.set), static_cast<double>(slid_.after), slid_.undo,
                    static_cast<double>(now));
        std::fflush(stdout);
      }
    } else if (what == "try" || what == "tryhaul") {  // (pressed or dragged, what it changed, taken back)
      std::string name, read;
      std::getline(in >> std::ws, name, '|');
      std::getline(in >> std::ws, read);
      while (!name.empty() && name.back() == ' ') name.pop_back();
      lines_.insert(lines_.begin(), {"mark", (what == "try" ? "hit " : "haul ") + name, "wait 10", "ready", "since " + name, "do " + read, "back", "wait 10", "ready"});
    } else if (what == "mark") {
      slid_.undo = commands->UndoPlace();
    } else if (what == "since") {
      std::printf("takumi test: tried: %d steps: %s\n", commands->UndoPlace() - slid_.undo, whole.c_str() + 6);
    } else if (what == "back") {
      if (commands->UndoPlace() > slid_.undo) lines_.push_front("hit ##undo");
    } else if (what == "sweep") {
      std::vector<std::string> all;
      for (const Control& c : seen_)
        if (c.slider && c.enabled && !c.name.starts_with("##")) {  // (not the sky bar's hour)
          float at = (c.value - c.low) / std::max(c.high - c.low, 1e-6f);
          if (c.bySquare) at = std::sqrt(std::max(at, 0.0f));
          all.push_back(std::string("slide ") + (at > 0.4f && at < 0.85f ? "0.2 " : "0.65 ") + (c.heading.empty() ? "" : c.heading + "/") + c.name);
        }
      lines_.insert(lines_.begin(), all.begin(), all.end());
    } else if (what == "names") {
      for (const Control& c : seen_) std::printf("takumi test: name: %s | %s | %s %.5g [%.5g .. %.5g] at %.0f %.0f\n", c.heading.c_str(), c.name.c_str(), c.slider ? "slider" : c.enabled ? "button" : "off", static_cast<double>(c.value), static_cast<double>(c.low), static_cast<double>(c.high), static_cast<double>((c.from.x + c.to.x) / 2), static_cast<double>((c.from.y + c.to.y) / 2));
      std::fflush(stdout);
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
    } else if (what == "do" || what == "theirs" || what == "start") {  // (start: the next step does not wait for it)
      std::string name, values, why;
      in >> name;
      std::getline(in, values);
      render::JsonValue v;
      render::ReadJson(values.empty() ? "{}" : values, &v, &why);
      commands->Run(name, v, [name](bool ok, const std::string& json) {
        std::printf("takumi test: %s%s: %.60000s\n", name.c_str(), ok ? "" : " failed", json.c_str());
      }, what == "theirs" ? "channel" : "window");
      if (what != "start") wait_ = 5, quiet_ = true;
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
