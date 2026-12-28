// [fxtable] A table from the game's ids to places in a frame's lists, filled anew every frame: open addressing in one block of
// memory, cleared by a count. (A std::unordered_map asks for a node an entry and lets go of it again, every frame, and each
// look-up walks to one: with a late game's thousands of ids mostly waiting for the memory on a processor with an ordinary cache.)
// Used as the map was: find / end / count / [] / clear; nothing is ever taken out of it alone.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace render {

class IdTable {
 public:
  struct Entry {
    uint32_t first = 0, second = 0, round = 0;
  };
  const Entry* end() const { return nullptr; }
  const Entry* find(uint32_t id) const {
    if (entries_.empty()) return nullptr;
    for (size_t at = Place(id);; at = (at + 1) & (entries_.size() - 1)) {
      const Entry& e = entries_[at];
      if (e.round != round_) return nullptr;
      if (e.first == id) return &e;
    }
  }
  size_t count(uint32_t id) const { return find(id) ? 1 : 0; }
  uint32_t& operator[](uint32_t id) {
    if ((held_ + 1) * 2 > entries_.size()) Grow();
    Entry& e = Slot(id);
    if (e.round != round_) e = {id, 0, round_}, ++held_;
    return e.second;
  }
  void clear() {
    held_ = 0;
    if (++round_ == 0) {  // (once round the count: no entry may look like this round's)
      entries_.assign(entries_.size(), Entry{});
      round_ = 1;
    }
  }

 private:
  size_t Place(uint32_t id) const { return (id * 0x9E3779B1u >> 7) & (entries_.size() - 1); }
  Entry& Slot(uint32_t id) {
    size_t at = Place(id);
    while (entries_[at].round == round_ && entries_[at].first != id) at = (at + 1) & (entries_.size() - 1);
    return entries_[at];
  }
  void Grow() {
    std::vector<Entry> old(entries_.empty() ? 256 : entries_.size() * 2);
    old.swap(entries_);
    for (const Entry& e : old)
      if (e.round == round_) Slot(e.first) = e;
  }
  std::vector<Entry> entries_;  // (a power of two, at most half full)
  size_t held_ = 0;
  uint32_t round_ = 1;
};

}  // namespace render
