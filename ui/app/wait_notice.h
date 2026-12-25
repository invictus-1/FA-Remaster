// wait_notice.h - a small window that says what a long start is doing, with a bar (ours): before the program's own window is
// there. Used from one thread, the program's first. Without a window system nothing is shown.
#pragma once
#include <memory>
#include <string>

namespace moho::ui {

class WaitNotice {
 public:
  WaitNotice(const std::string& title, const std::string& line1, const std::string& line2);
  ~WaitNotice();
  WaitNotice(const WaitNotice&) = delete;
  WaitNotice& operator=(const WaitNotice&) = delete;
  // Leaves it standing until LetGo, called when the program's own window is there: the program stays the one in front.
  static void Keep(std::unique_ptr<WaitNotice> notice);
  static void LetGo();
  void Share(float share);  // 0 to 1; the window's messages are handled here, so call it often

 private:
  struct State;
  State* s_ = nullptr;
};

}  // namespace moho::ui
