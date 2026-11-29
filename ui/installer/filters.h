// filters.h - the per-file block filters of "fapack 2" undone (docs/ui-answers.md, "fapack 2", "The filters, byte by
// byte"; ui/tools/package.py unfilter_body is the reference). An entry's bytes arrive in order, as inflate gives them,
// and are written straight to their places in the file's buffer: no second copy of the entry is ever held.
//   t16 / t8: the bytes of each block position together (S = 16 or 8): F[i*n + k] = W[S*k + i].
//   bc7m: byte 0 of every 16-byte block first (n bytes); then, mode by mode (0..7, then 8 = byte 0 is zero), the other
//   15 bytes of that mode's blocks by position: byte j of the r-th block of mode m is G_m[(j-1)*c_m + r].
// The first `header` bytes (the DDS header, 128 or 148) and the tail after the last whole block are as they are.
#pragma once
#include "common.h"

namespace fas {

enum class FilterKind { None = 0, T16, T8, Bc7m };

// "t16", "t8", "bc7m" -> the kind; anything else -> None with false.
bool FilterByName(const std::string& name, FilterKind& kind);

class Unfilter {
public:
    // The file is `total` bytes; its first `header` bytes are copied as they are. `out` is resized to `total` (its
    // capacity is kept between files, so that one buffer serves a whole pack).
    void Begin(FilterKind kind, uint32_t header, uint64_t total, std::vector<uint8_t>& out);
    // The entry's next bytes; false when more come than the file holds.
    bool Feed(const uint8_t* d, size_t n);
    // Whether every byte came (the entry's size is the file's).
    bool Complete() const { return pos_ == total_; }

private:
    void Bc7Groups();
    FilterKind kind_ = FilterKind::None;
    uint64_t header_ = 0, total_ = 0, pos_ = 0;
    uint64_t n_ = 0;     // whole blocks in the body
    uint64_t s_ = 16;    // block size
    uint8_t* out_ = nullptr;
    // bc7m: the blocks of each mode in ascending order (one array, grouped by mode), each group's first block in it and
    // its count, and where each group's bytes begin in the body.
    std::vector<uint32_t> order_;
    uint64_t start_[10] = {}, count_[9] = {}, gbeg_[10] = {};
    bool groups_ = false;
};

}  // namespace fas
