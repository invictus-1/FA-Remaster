// filters.cpp - Unfilter of filters.h.
#include "filters.h"

#include <algorithm>
#include <cstring>

namespace fas {

bool FilterByName(const std::string& name, FilterKind& kind) {
    if (name == "t16") kind = FilterKind::T16;
    else if (name == "t8") kind = FilterKind::T8;
    else if (name == "bc7m") kind = FilterKind::Bc7m;
    else { kind = FilterKind::None; return false; }
    return true;
}

namespace {

// The mode of a BC7 block by its byte 0: the position of the lowest set bit; 8 when the byte is 0 (no valid mode).
inline unsigned Bc7Mode(uint8_t b) {
    if (b == 0) return 8;
    unsigned m = 0;
    while (!(b & 1)) { b >>= 1; ++m; }
    return m;
}

}  // namespace

void Unfilter::Begin(FilterKind kind, uint32_t header, uint64_t total, std::vector<uint8_t>& out) {
    kind_ = kind;
    header_ = std::min<uint64_t>(header, total);
    total_ = total;
    pos_ = 0;
    out.resize((size_t)total);
    out_ = out.data();
    s_ = kind == FilterKind::T8 ? 8 : 16;
    n_ = kind == FilterKind::None ? 0 : (total_ - header_) / s_;
    groups_ = false;
    order_.clear();
    if (kind_ == FilterKind::Bc7m && n_ == 0) Bc7Groups();
}

void Unfilter::Bc7Groups() {
    // Every block's mode from its byte 0 (already in place at out[h + 16k]); the blocks of each mode in ascending order.
    for (auto& c : count_) c = 0;
    const uint8_t* body = out_ + header_;
    for (uint64_t k = 0; k < n_; ++k) ++count_[Bc7Mode(body[16 * k])];
    start_[0] = 0;
    for (int m = 0; m < 9; ++m) start_[m + 1] = start_[m] + count_[m];
    order_.resize((size_t)n_);
    uint64_t at[9];
    for (int m = 0; m < 9; ++m) at[m] = start_[m];
    for (uint64_t k = 0; k < n_; ++k) order_[(size_t)at[Bc7Mode(body[16 * k])]++] = (uint32_t)k;
    // (group m's bytes begin after byte 0 of every block and the groups before it: n + 15 * (blocks of modes < m))
    for (int m = 0; m <= 9; ++m) gbeg_[m] = n_ + 15 * start_[std::min(m, 9)];
    groups_ = true;
}

bool Unfilter::Feed(const uint8_t* d, size_t len) {
    if (len > total_ - pos_) return false;
    while (len > 0) {
        if (pos_ < header_ || kind_ == FilterKind::None) {
            // The DDS header (or a file without a filter): as it is.
            size_t run = (size_t)std::min<uint64_t>(len, (kind_ == FilterKind::None ? total_ : header_) - pos_);
            memcpy(out_ + pos_, d, run);
            pos_ += run; d += run; len -= run;
            continue;
        }
        uint8_t* body = out_ + header_;
        const uint64_t q = pos_ - header_;
        if (kind_ == FilterKind::Bc7m) {
            if (q < n_) {
                // byte 0 of block q
                size_t run = (size_t)std::min<uint64_t>(len, n_ - q);
                for (size_t t = 0; t < run; ++t) body[16 * (q + t)] = d[t];
                pos_ += run; d += run; len -= run;
                if (pos_ - header_ == n_) Bc7Groups();
                continue;
            }
            if (q < 16 * n_) {
                // which mode's group, then byte j of its r-th block (r runs over the group's blocks for a fixed j)
                int m = 0;
                while (m < 8 && q >= gbeg_[m + 1]) ++m;
                const uint64_t c = count_[m], o = q - gbeg_[m];
                const uint64_t j = o / c + 1, r = o % c;
                size_t run = (size_t)std::min<uint64_t>(len, c - r);
                const uint32_t* ord = order_.data() + start_[m] + r;
                for (size_t t = 0; t < run; ++t) body[16 * (uint64_t)ord[t] + j] = d[t];
                pos_ += run; d += run; len -= run;
                continue;
            }
        } else if (q < s_ * n_) {
            // t16 / t8: position i of every block in a row
            const uint64_t i = q / n_, k = q % n_;
            size_t run = (size_t)std::min<uint64_t>(len, n_ - k);
            uint8_t* o = body + s_ * k + i;
            for (size_t t = 0; t < run; ++t) o[s_ * t] = d[t];
            pos_ += run; d += run; len -= run;
            continue;
        }
        // The tail after the last whole block: as it is.
        size_t run = (size_t)std::min<uint64_t>(len, total_ - pos_);
        memcpy(out_ + pos_, d, run);
        pos_ += run; d += run; len -= run;
    }
    return true;
}

}  // namespace fas
