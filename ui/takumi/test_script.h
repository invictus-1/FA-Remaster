// For tests: the panels driven by a file instead of the mouse (the environment's MOHO64MAP_SCRIPT), one line a step:
//   wait <frames>   ready (until no command is at work)   move <x> <y>   down   up   click <x> <y>   twice <x> <y>   drag <x> <y> <frames>
//   clock <label> (the time since the start and the last clock, frames, the longest and mean frame since it; for costs)
//   awake <0 or 1> (pictures without a wait, as while a hand moves the mouse)
//   tap <x> <y> <label> (a click, timed from the button's release: to the next picture, and until no command is at work and that is drawn)
//   shift <0 or 1>   type <text>   key <a letter, with Ctrl>   press <delete, enter or escape>   wheel <steps>   middle <0 or 1>   right <0 or 1>   shot <file.ppm: the window with its panels>   say <text>   do <command> <values as JSON>   close (the window)   quit
// "messages" instead of a file: the mouse comes as window messages sent by a test, the real one being somewhere else.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace render {
class WorldPicture;
}
namespace maptool {
class MapCommands;
}

namespace takumi {

class TestScript {
 public:
  void Read();
  bool Running() const { return running_; }
  bool Messages() const { return messages_; }
  void Step(render::WorldPicture* picture, maptool::MapCommands* commands);  // once a frame, before ImGui::NewFrame

 private:
  std::deque<std::string> lines_;
  bool running_ = false, messages_ = false;
  int wait_ = 0, moves_ = 0;
  float x_ = -1, y_ = -1, toX_ = 0, toY_ = 0;
  bool quiet_ = false, awake_ = false;
  int tap_ = 0;  // (1: the button goes down next, 2: up next, 3: the answer is waited for)
  int64_t tapUp_ = 0, tapFirst_ = 0, tapLongest_ = 0;
  int tapFrames_ = 0;
  bool tapIdle_ = false;
  std::string tapLabel_;
  std::vector<uint8_t> pixels_;
  std::string file_;
  int64_t start_ = 0, last_ = 0, lastClock_ = 0;  // (QueryPerformanceCounter: the script's start, the frame before, the last clock)
  int64_t frames_ = 0, longest_ = 0;               // (since the last clock)
};

}  // namespace takumi
