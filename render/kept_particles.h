// [partkeep] The particles kept on the card from frame to frame (Particles::keepOnCard). A particle never changes once it is
// born: the shaders work out where it is from its start and its age. So each set of them has a room of its own in one buffer
// on the card, where its particles lie in the order they were born in, and a frame sends only the newborn - not all that live,
// 20 MB in a large battle, which each pass then read from main memory.
//
// Those over at the front of a set are passed over; those over between others stay until the set is tidied, as quads of no size
// (the shader compares their age as Over does). A set is tidied - those over dropped, the rest sent again - when it has come to
// the end of its room, or when many of it are over: each particle is then sent a few times in its life, not once a frame.
//
// Nothing here needs a card: the sets' places and what is to be sent (Step); the caller sends it (Particles::GatherKept).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace render {

template <class P>  // (a particle: startTime, lifetime in seconds)
class KeptParticles {
 public:
  static constexpr uint32_t kMost = (1u << 24) / 5 / 1024 * 1024;  // (a set's first row reaches the shader as a float: exact below 2^24)

  // One set's place. `over`: so many at the front of its particles are over; `sent`: so many of them lie on the card, the first
  // at `first`; all counted in particles. Its room: `room` from `base` (0: none yet).
  struct Place {
    uint32_t base = 0, room = 0, first = 0;
    size_t over = 0, sent = 0, seen = 0;  // (seen: so many there were at the last Step)
    bool asks = false;
  };
  struct Set {
    std::vector<P>* particles;
    Place* place;
  };
  struct Range {  // `count` particles from `from` to lie on the card from `to` on
    uint32_t to;
    const P* from;
    size_t count;
  };

  static bool Over(const P& p, float now) { return now - p.startTime >= p.lifetime; }

  // All sets' places at `now`, and what is to be sent (valid until the sets' particles change). False: they do not fit any
  // more; `capacity` is then what the buffer must hold (above kMost: too many for this way), all is to be sent again (Reset).
  bool Step(const std::vector<Set>& sets, float now, std::vector<Range>* send) {
    send->clear();
    const bool back = now < last_;  // (the clock set back: what was over by then stays gone, as it always has)
    const float before = last_;
    last_ = now;
    ++step_;
    bool ask = false;
    for (size_t i = 0; i < sets.size(); ++i) {
      Place& at = *sets[i].place;
      if (back) Tidy(*sets[i].particles, &at, before, std::min(at.seen, sets[i].particles->size()));  // (not the newborn)
      Look(*sets[i].particles, &at, now, (step_ + i) % kEvery == 0);
      ask = ask || at.asks;
    }
    if (ask && !Rooms(sets, now)) return false;
    for (const Set& s : sets) {
      s.place->seen = s.particles->size();
      if (s.place->sent >= s.particles->size()) continue;
      // (those over before they were ever sent are not)
      const size_t from = std::max(s.place->sent, s.place->over);
      if (from < s.particles->size()) send->push_back({s.place->first + static_cast<uint32_t>(from), s.particles->data() + from, s.particles->size() - from});
      s.place->sent = s.particles->size();
    }
    return true;
  }
  // The buffer is another, of `capacity` particles (or the card holds nothing of these any more): all rooms anew.
  void Reset(const std::vector<Set>& sets, uint32_t capacity) {
    this->capacity = capacity;
    used_ = 0;
    for (std::vector<uint32_t>& f : free_) f.clear();
    for (const Set& s : sets) {
      const size_t over = s.place->over, seen = s.place->seen;
      *s.place = {};
      s.place->over = over;
      s.place->seen = seen;
    }
  }
  // A set goes: its room is free.
  void Drop(Place* at) {
    Free(at->base, at->room);
    *at = {};
  }
  // The particle `index` of a set was changed after its birth: it is sent again, and those after it.
  static void Changed(Place* at, size_t index) { at->sent = std::min(at->sent, index); }

  uint32_t capacity = 0;  // what the buffer holds, in particles

 private:
  static constexpr uint32_t kEvery = 32;       // (a set is looked through for those over between others every so many frames)
  static constexpr uint32_t kSmallest = 64;    // the smallest room
  static constexpr size_t kMany = 256;

  // Those over at `now` among the first `count` dropped.
  static void Tidy(std::vector<P>& ps, Place* at, float now, size_t count) {
    const auto end = ps.begin() + static_cast<std::ptrdiff_t>(count);
    ps.erase(std::remove_if(ps.begin(), end, [now](const P& p) { return Over(p, now); }), end);
    at->over = at->sent = 0;
    at->first = at->base;
  }
  static void Look(std::vector<P>& ps, Place* at, float now, bool through) {
    while (at->over < ps.size() && Over(ps[at->over], now)) ++at->over;
    if (at->over == ps.size()) {  // (none lives)
      ps.clear();
      at->over = at->sent = 0;
      at->first = at->base;
      at->asks = false;
      return;
    }
    if (through && ps.size() - at->over > kMany) {
      size_t gone = 0;
      for (size_t i = at->over; i < ps.size(); ++i) gone += Over(ps[i], now);
      if (gone > kMany && gone * 3 > ps.size() - at->over) Tidy(ps, at, now, ps.size());
    }
    if (at->over > kMany && at->over * 2 > ps.size()) {  // (the memory here: those over at the front let go of; the card's stay as they lie)
      ps.erase(ps.begin(), ps.begin() + static_cast<std::ptrdiff_t>(at->over));
      at->first += static_cast<uint32_t>(at->over);
      at->sent -= std::min(at->sent, at->over);
      at->over = 0;
    }
    at->asks = false;
    if (at->first + ps.size() > static_cast<size_t>(at->base) + at->room) {  // (the room's end)
      Tidy(ps, at, now, ps.size());
      // (a room it would soon fill again is too small)
      at->asks = ps.size() + ps.size() / 4 > at->room;
    }
  }
  // The rooms' sizes: 64, 96, 128, 192, 256, ... particles.
  static uint32_t Size(int c) { return (c & 1 ? kSmallest + kSmallest / 2 : kSmallest) << (c / 2); }
  static int Class(size_t count) {
    int c = 0;
    while (c < kClasses && Size(c) < count) ++c;
    return c;  // (kClasses: none is so large)
  }
  static size_t Wanted(size_t live) { return live + live / 2; }  // (the room asked for so many)
  void Free(uint32_t base, uint32_t room) {
    if (room) free_[Class(room)].push_back(base);
  }
  bool Take(size_t count, Place* at) {
    const int c = Class(count);
    if (c >= kClasses) return false;
    const uint32_t room = Size(c);
    if (!free_[c].empty()) {
      at->base = free_[c].back();
      free_[c].pop_back();
    } else if (static_cast<uint64_t>(used_) + room <= capacity) {
      at->base = used_;
      used_ += room;
    } else {
      return false;
    }
    at->room = room;
    at->first = at->base;
    return true;
  }
  bool Rooms(const std::vector<Set>& sets, float now) {
    bool fits = true;
    for (const Set& s : sets) {
      if (!s.place->asks) continue;
      Free(s.place->base, s.place->room);
      s.place->base = s.place->room = s.place->first = 0;
      if (fits && Take(Wanted(s.particles->size()), s.place)) s.place->asks = false;
      else fits = false;
    }
    if (fits) return true;
    // (all rooms anew: in this buffer when they leave a good part of it free, else in a larger)
    for (const Set& s : sets) Tidy(*s.particles, s.place, now, s.particles->size());  // (all are sent again: only those that live)
    uint64_t need = 0;
    for (const Set& s : sets)
      if (const int c = Class(Wanted(s.particles->size())); !s.particles->empty()) need += c < kClasses ? Size(c) : kMost + 1;  // (a set too large for any room: too many)
    uint64_t want = std::max<uint64_t>(capacity, kFirst);
    while (want < need + need / 4) want = (want + want / 2 + 1023) / 1024 * 1024;
    const uint32_t wanted = need > kMost ? kMost + 1 : static_cast<uint32_t>(std::min<uint64_t>(want, kMost));
    if (wanted != capacity) {
      capacity = wanted;
      return false;
    }
    Reset(sets, capacity);
    for (const Set& s : sets) {
      s.place->first = 0;
      if (!s.particles->empty() && !Take(Wanted(s.particles->size()), s.place)) return false;
    }
    return true;
  }

  static constexpr uint32_t kFirst = 1u << 17;  // the first buffer's particles (10 MB)
  static constexpr int kClasses = 32;           // (rooms of 64 to 3 million)
  std::vector<uint32_t> free_[kClasses];
  uint32_t used_ = 0;  // the buffer's part handed out so far
  uint32_t step_ = 0;
  float last_ = -1e30f;
};

}  // namespace render
