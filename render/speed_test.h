// [speedtest] How fast the graphics card is: a short test for a first start's advice (WorldPicture::SuggestedPreset). A fixed
// piece of work of its own - no map, no look of the game - drawn beside a live picture (the menu's) for about a second and
// timed by the card's own clock (Device::Mark, TakeTimes): what the processor does meanwhile, the screen's rate and the
// shaders being compiled do not count.
//
// Two kinds of work, for two cards may differ in one and not in the other: "sums" (the shaders' arithmetic, as a lit pixel
// has it) and "memory" (large textures read all over and written, as the passes over the whole picture do). Each one's load
// is raised until it takes the card a few milliseconds, then held for some twenty frames; of those the quickest quarter
// counts: a card that stood idle raises its clock only after some frames of work, and other programs' work gets between.
//
// What comes out is a time for one unit of each kind. Held against the same two numbers of the card the presets were
// measured on it says about how long this card takes for a preset's picture (CardSpeed::PresetMs): an estimate for advice -
// the first match's own measure decides.
#pragma once

#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "gfx.h"

namespace render {

// A card's result: milliseconds for one unit of each kind of work. Both above 0: known.
struct CardSpeed {
  static constexpr int kVersion = 1;  // (one more whenever the work or what is counted changes: old results are then not taken)
  double sums = 0, memory = 0;
  bool Known() const { return sums > 0 && memory > 0; }
  // About how long the card takes for the world's picture at `megapixels` with the interface's preset (0 Off, 1 Low, 2
  // Medium, 3 High, 4 Ultra), in milliseconds; below 0: not known (no result, or no such preset, or not measured yet).
  // [fsradvice] `fsr3Megapixels`: the window's, where FSR 3 brings the picture up to it (its own passes cost by the window's size); 0: it does not.
  double PresetMs(int preset, double megapixels, double fsr3Megapixels = 0) const;
  // A line of text a host keeps (the card, its driver, the version and the result), and the result read back from one: false,
  // and nothing changed, when the line is another card's, another driver's or another version's.
  std::string Text(const std::string& card) const;
  bool FromText(const std::string& text, const std::string& card);
};

class SpeedTest {
 public:
  ~SpeedTest();
  // From the next frame on. Nothing when it runs already.
  void Start();
  // Under way: until it has ended, or until it has waited too long (for frames that never came - a window that draws none -
  // or for its shaders behind others): a host that waits for it waits no longer than that.
  bool Running() const;
  bool Underway() const { return running_; }  // (the same without the limits: it still wants Frame called, which ends it)
  // Ended now, without a result, all it made let go of. Between frames or within one, outside a pass.
  void Stop(gfx::Device& device);
  // It ended without a result (its shaders could not be made, the device tells no times, it took too long, or Stop).
  bool Failed() const { return failed_; }
  // Within a frame, before its passes: the frame's share of the work, marked; and what the card said of the frames before.
  // The last call lets go of all it made.
  void Frame(gfx::Device& device);
  // The device is gone, and all made with it: the test, where it ran, ended without a result.
  void DeviceGone();
  const CardSpeed& Result() const { return result_; }

 private:
  static constexpr int kKinds = 2;
  struct Kind {
    gfx::Pipeline pipeline;
    int load = 0;       // its rounds this frame
    int settled = 0;    // frames at this load (the card's times come some frames late)
    bool held = false;  // (the load found: from here on its times count)
    std::vector<double> times;  // milliseconds a unit
  };
  bool Make(gfx::Device& device);
  void End(gfx::Device& device, bool failed);
  Kind kinds_[kKinds];
  gfx::Pipeline fill_;  // (what writes source_, once)
  gfx::Texture source_, target_;
  bool running_ = false, failed_ = false, made_ = false, ready_ = false;
  int frames_ = 0;
  std::chrono::steady_clock::time_point asked_, began_;  // Start; its first frame with all its shaders made
  CardSpeed result_;
};

}  // namespace render
