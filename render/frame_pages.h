// [framepages] The pages of upload memory one frame slot hands out pieces of (constants, dynamic buffers, what is copied
// into textures), kept from frame to frame: which page a piece goes into, when one is made and when one is let go of. The
// two backends (gfx_d3d12.cpp, gfx_vulkan.cpp) make and free the pages themselves; nothing here needs a card.
//
// Pieces no larger than a page are laid one after the other through the pages in order. A larger piece gets a page of its
// own, the smallest kept one it fits, or a new one with a quarter to spare. Before, such a piece got a page of just its size
// in the same row: grown a little since (the particles of a growing battle, 20 MB and more), it no longer fitted there, every
// page was passed over on the way to the row's end, and a new one was made there for it and for all that came after it -
// at each new peak, in each slot, never given back.
//
// A page no frame of the slot has used for kIdle frames is let go of: what a battle took comes back after it.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace render {

template <class Page>
class FramePages {
 public:
  static constexpr uint32_t kIdle = 2048;  // (frames of the slot: a minute at a hundred frames a second - what comes now and then finds its page)

  struct Place {
    Page* page = nullptr;  // (null: a page was needed and could not be made)
    size_t offset = 0;
  };

  // A new frame of the slot, its last one done on the card: all pages free again; `letGo(Page&)` for each given up.
  template <class LetGo>
  void Begin(LetGo letGo) {
    ++frame_;
    at_ = offset_ = 0;
    // (the row's pages are used in order: those idle are its last)
    while (!row_.empty() && frame_ - row_.back().used > kIdle) letGo(row_.back().page), row_.pop_back();
    for (size_t i = 0; i < own_.size();) {
      own_[i].taken = false;
      if (frame_ - own_[i].used > kIdle) {
        letGo(own_[i].page);
        own_[i] = std::move(own_.back());
        own_.pop_back();
      } else {
        ++i;
      }
    }
  }

  // Room for `size` bytes at `align` (a power of two, at most 64 KB), in pages of `pageSize`; `make(size, Page*)` makes a
  // page of that many bytes (false: it cannot).
  template <class Make>
  Place Take(size_t size, size_t align, size_t pageSize, Make make) {
    if (size > pageSize) {
      Kept* best = nullptr;
      for (Kept& k : own_)
        if (!k.taken && k.size >= size && (!best || k.size < best->size)) best = &k;
      if (!best) {
        constexpr size_t kStep = size_t{1} << 20;
        Kept k;
        k.size = (size + size / 4 + kStep - 1) / kStep * kStep;
        if (!make(k.size, &k.page)) return {};
        own_.push_back(std::move(k));
        best = &own_.back();
      }
      best->taken = true;
      best->used = frame_;
      return {&best->page, 0};
    }
    for (;;) {
      if (at_ < row_.size()) {
        Kept& k = row_[at_];
        const size_t from = (offset_ + align - 1) / align * align;
        if (from + size <= k.size) {
          offset_ = from + size;
          k.used = frame_;
          return {&k.page, from};
        }
        ++at_;
        offset_ = 0;
        continue;
      }
      Kept k;
      k.size = pageSize;
      k.used = frame_;
      if (!make(k.size, &k.page)) return {};
      row_.push_back(std::move(k));
    }
  }

  // All pages (the device's end), and how many bytes they are.
  template <class Each>
  void ForEach(Each each) {
    for (Kept& k : row_) each(k.page);
    for (Kept& k : own_) each(k.page);
  }
  size_t Bytes() const {
    size_t sum = 0;
    for (const Kept& k : row_) sum += k.size;
    for (const Kept& k : own_) sum += k.size;
    return sum;
  }

 private:
  struct Kept {
    Page page{};
    size_t size = 0;
    uint32_t used = 0;   // the slot's frame that took a piece of it last
    bool taken = false;  // (one of own_: by a piece of this frame)
  };
  std::vector<Kept> row_, own_;  // own_: a page a piece
  size_t at_ = 0, offset_ = 0;
  uint32_t frame_ = 0;
};

}  // namespace render
