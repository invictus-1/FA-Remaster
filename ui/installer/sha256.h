// sha256.h - SHA-256 through Windows' own CNG (bcrypt.dll). The algorithm handle is opened once and shared; a hash in
// progress can be copied (Copy), so that a download can go back to where a part began when that part starts again.
#pragma once
#include "common.h"

#include <bcrypt.h>

#include <algorithm>
#include <string>

namespace fas {

class Sha256 {
public:
    Sha256() { if (Alg()) BCryptCreateHash(Alg(), &h_, nullptr, 0, nullptr, 0, 0); }
    ~Sha256() { if (h_) BCryptDestroyHash(h_); }
    Sha256(const Sha256& o) { if (o.h_) BCryptDuplicateHash(o.h_, &h_, nullptr, 0, 0); }
    Sha256& operator=(const Sha256& o) {
        if (this != &o) {
            if (h_) BCryptDestroyHash(h_);
            h_ = nullptr;
            if (o.h_) BCryptDuplicateHash(o.h_, &h_, nullptr, 0, 0);
        }
        return *this;
    }
    void Update(const uint8_t* d, size_t n) {
        // (BCryptHashData takes at most 4 GB at once: fed in pieces)
        while (h_ && n > 0) {
            ULONG k = (ULONG)std::min<size_t>(n, 1u << 30);
            BCryptHashData(h_, (PUCHAR)d, k, 0);
            d += k;
            n -= k;
        }
    }
    // The digest as 64 lower-case hex digits. Finishing consumes the hash: a copy is finished, this one stays usable.
    std::string Hex() const {
        Sha256 c(*this);
        uint8_t out[32] = {};
        if (c.h_) BCryptFinishHash(c.h_, out, 32, 0);
        static const char* x = "0123456789abcdef";
        std::string s;
        for (uint8_t b : out) { s += x[b >> 4]; s += x[b & 15]; }
        return s;
    }

private:
    static BCRYPT_ALG_HANDLE Alg() {
        static BCRYPT_ALG_HANDLE alg = [] {
            BCRYPT_ALG_HANDLE a = nullptr;
            BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
            return a;
        }();
        return alg;
    }
    BCRYPT_HASH_HANDLE h_ = nullptr;
};

}  // namespace fas
