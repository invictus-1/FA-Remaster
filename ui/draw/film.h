// The main menu's film (Chris, 2026-12-18: "Yes, video + still"): a looped video behind the main menu in place of the
// live flight over Seton's Clutch Remastered, filmed ahead by the visuals chat, so the menu starts at once and never
// lags. Its first frame is also a picture of its own (a JPG beside the video), shown at once: from the first frame
// the menu shows, before the video's first picture is decoded (and alone where no video can be played).
//
// The files: <folder>/menu_<height>.mp4 and <folder>/menu_<height>.jpg for the heights 2160, 1440 and 1080 (whichever
// are there); the one for a window is the smallest at or above its height, else the largest (Find). The video:
// H.264 in MP4, no sound, its last frame flowing into its first (the loop is inside the file: here the video simply
// starts again from its first frame, a key frame).
//
// Windows: Media Foundation (part of Windows; an "N" edition without the Media Feature Pack has none: the still
// alone then), its Source Reader on a thread of this player's own, giving 32-bit pixels a few frames ahead of the
// menu's clock. Elsewhere, for now: the still alone. Ours.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "draw/film_clock.h"

namespace moho::ui {

class FilmPlayer {
 public:
  // The film for a window `height` pixels high in `folder`: the video's path, and the still's in `still` (either may
  // be empty when that file is not there; both empty: no film there).
  static std::string Find(const std::string& folder, int height, std::string* still);

  FilmPlayer() = default;
  ~FilmPlayer();
  FilmPlayer(const FilmPlayer&) = delete;
  FilmPlayer& operator=(const FilmPlayer&) = delete;

  // Begins: the still read and the video opened and decoded on a thread of the player's own (nothing waits here).
  // `stillData`: the still's own bytes (a picture file's), in place of a file.
  void Open(const std::string& video, const std::string& still, std::string stillData = {});
  // Asks its thread to end, without waiting (the destructor waits: GameSession keeps an ended player until Finished, so
  // that the menu's frame never waits for a decode, a device or Media Foundation to let go).
  void Stop();
  bool Finished() const { return done_.load(); }

  // Once a frame while the film shows: the menu's clock moved on by `seconds` (the film's clock starts with its first
  // picture, and stands at most one picture past the one shown while nothing newer is decoded: a slow decoder slows the
  // film, no picture is passed over; a menu's frame that comes late passes over the pictures due meanwhile). True when
  // the picture to show (Shown) changed since the last call.
  bool Advance(double seconds);
  // The picture to show now (0xAARRGGBB, opaque, rows from the top; nullptr: none yet). It stays where it is until the
  // next Advance.
  const uint32_t* Shown(int* width, int* height) const;
  bool ShowsStill() const { return shownIsStill_; }
  bool StillTaken() const { return stillTaken_; }  // (the still was shown, before the video's first picture)

  // What it has done (tests, the log).
  struct Numbers {
    int stillW = 0, stillH = 0;     // the still read (0: none)
    int videoW = 0, videoH = 0;     // the video's size (0: not opened)
    double frameRate = 0, duration = 0;
    long long decoded = 0;          // pictures decoded
    long long shown = 0;            // pictures of the video shown
    long long skipped = 0;          // pictures decoded but never shown (the menu's frame came after the next one)
    int loops = 0;                  // times it started again from its first frame
    double decodeMsMax = 0;         // the longest decode of one picture (ms)
    double seekMsMax = 0;           // the longest start again (ms)
    int slowed = 0;                 // times the clock waited for the decoder
    bool hardware = false;          // the video card's decoder asked for and taken by Media Foundation (else the processor)
    std::string cardWhy;            // why not on the card ("": it is)
    bool videoFailed = false;
    std::string why;                // the video's failure ("": none)
  };
  Numbers Stats() const;

 private:
  struct Frame {
    std::vector<uint32_t> pixels;
    int width = 0, height = 0;
    long long time = 0;  // (100 ns units from the film's first picture, counting on over the loops)
  };
  void Run();
  void Fail(const std::string& why);
  Frame TakeFree();

  std::string video_, still_, stillData_;
  std::thread thread_;
  mutable std::mutex lock_;
  std::condition_variable wake_;
  bool quit_ = false;
  static constexpr size_t kAhead = 4;  // pictures decoded ahead of the clock
  std::deque<Frame> ready_;            // decoded, not shown yet (oldest first)
  std::vector<Frame> free_;            // buffers to decode into again
  Frame stillFrame_;                   // (the thread's, then handed over once)
  bool stillReady_ = false;
  Numbers numbers_;                    // (under lock_)

  // The menu's thread's.
  Frame shown_;
  bool shownIsStill_ = false, stillTaken_ = false, started_ = false, waiting_ = false;
  std::atomic<bool> done_{false};  // (its thread has ended: the destructor's join does not wait)
  FilmClock clock_;
};

}  // namespace moho::ui
