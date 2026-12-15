// A hash table in one piece of memory, for lists looked up afresh every frame: no allocation per key, emptied in no time.
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace render {

// Keys are whole numbers, 0 among them. A key's value stays until Clear or Keep; a pointer to one until the next Make,
// Clear or Keep. (Not for the order of its keys: nothing here may be walked through.)
template <class V>
class FlatMap {
 public:
  size_t Size() const { return size_; }

  V* Find(uint64_t key) {
    if (!size_) return nullptr;
    for (size_t i = Home(key);; i = (i + 1) & mask_) {
      Slot& s = slots_[i];
      if (s.round != round_) return nullptr;
      if (s.key == key) return &s.value;
    }
  }
  const V* Find(uint64_t key) const { return const_cast<FlatMap*>(this)->Find(key); }

  // The key's value and whether it was made now (V{}).
  std::pair<V*, bool> Make(uint64_t key) {
    if ((size_ + 1) * 2 > slots_.size()) Grow();
    for (size_t i = Home(key);; i = (i + 1) & mask_) {
      Slot& s = slots_[i];
      if (s.round != round_) {
        s.round = round_, s.key = key, s.value = V{};
        ++size_;
        return {&s.value, true};
      }
      if (s.key == key) return {&s.value, false};
    }
  }

  void Clear() {
    size_ = 0;
    if (++round_ == 0) {  // (once in four thousand million: the slots' rounds start over)
      for (Slot& s : slots_) s.round = 0;
      round_ = 1;
    }
  }

  // Only the values `keep` says yes to stay.
  template <class K>
  void Keep(K keep) {
    std::vector<Slot> old(slots_.size());
    old.swap(slots_);
    const uint32_t round = round_;
    round_ = 1;
    size_ = 0;
    for (const Slot& s : old)
      if (s.round == round && keep(s.value)) *Make(s.key).first = s.value;
  }

 private:
  struct Slot {
    uint64_t key = 0;
    uint32_t round = 0;  // (the table's round_ while the slot is taken)
    V value{};
  };

  size_t Home(uint64_t key) const {
    key *= 0x9e3779b97f4a7c15ull;
    return static_cast<size_t>(key ^ (key >> 32)) & mask_;
  }
  void Grow() {
    std::vector<Slot> old(slots_.empty() ? 64 : slots_.size() * 2);
    old.swap(slots_);
    mask_ = slots_.size() - 1;
    const uint32_t round = round_;
    round_ = 1;
    size_ = 0;
    for (const Slot& s : old)
      if (s.round == round) *Make(s.key).first = s.value;
  }

  std::vector<Slot> slots_;
  size_t mask_ = 0, size_ = 0;
  uint32_t round_ = 1;
};

}  // namespace render
