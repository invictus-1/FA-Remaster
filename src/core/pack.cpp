#include "core/pack.h"

#include <cstring>

namespace moho::pack {
namespace {

// The packed form: pairs of (plain bytes, a match). One byte holds both lengths (high four bits the plain count, low four
// the match's length - 4; 15 in either goes on in bytes added up until one is under 255), then the plain bytes, then the
// match's distance (two bytes, 1 .. 65535). The last pair has no match: the output is full after its plain bytes.
constexpr int kBits = 15;
constexpr size_t kMin = 4, kFar = 65535;

inline uint32_t Load32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}
inline uint64_t Load64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return v;
}
inline uint32_t Hash(uint32_t v) { return (v * 2654435761u) >> (32 - kBits); }

void PutLength(std::vector<uint8_t>& o, size_t n) {  // (what is left after the 15)
  for (; n >= 255; n -= 255) o.push_back(255);
  o.push_back(static_cast<uint8_t>(n));
}
void PutPair(std::vector<uint8_t>& o, const uint8_t* plain, size_t count, size_t match, size_t dist) {
  const size_t m = match ? match - kMin : 0;
  o.push_back(static_cast<uint8_t>((count < 15 ? count : 15) << 4 | (m < 15 ? m : 15)));
  if (count >= 15) PutLength(o, count - 15);
  o.insert(o.end(), plain, plain + count);
  if (!match) return;
  o.push_back(static_cast<uint8_t>(dist));
  o.push_back(static_cast<uint8_t>(dist >> 8));
  if (m >= 15) PutLength(o, m - 15);
}

}  // namespace

void Pack(const uint8_t* in, size_t n, std::vector<uint8_t>* out) {
  std::vector<uint8_t>& o = *out;
  o.clear();
  o.reserve(n / 3 + 64);
  std::vector<uint32_t> seen(size_t{1} << kBits, 0xffffffffu);
  size_t at = 0, from = 0;
  uint32_t misses = 0;
  while (at + 8 <= n) {
    const uint32_t v = Load32(in + at);
    uint32_t& slot = seen[Hash(v)];
    const size_t was = slot;
    slot = static_cast<uint32_t>(at);
    if (was == 0xffffffffu || at - was > kFar || Load32(in + was) != v) {
      at += 1 + (misses++ >> 6);  // (data that does not repeat is stepped over faster and faster)
      continue;
    }
    misses = 0;
    size_t len = kMin;
    while (at + len + 8 <= n) {
      const uint64_t x = Load64(in + at + len) ^ Load64(in + was + len);
      if (x) {
        len += static_cast<size_t>(__builtin_ctzll(x)) / 8;
        break;
      }
      len += 8;
    }
    if (at + len + 8 > n)
      while (at + len < n && in[at + len] == in[was + len]) ++len;
    PutPair(o, in + from, at - from, len, at - was);
    at += len;
    from = at;
  }
  PutPair(o, in + from, n - from, 0, 0);
}

bool Unpack(const uint8_t* in, size_t size, uint8_t* out, size_t n) {
  const uint8_t *p = in, *end = in + size;
  size_t at = 0;
  auto more = [&](size_t* len) {
    for (;;) {
      if (p == end) return false;
      const uint8_t b = *p++;
      *len += b;
      if (b < 255) return true;
      if (*len > n) return false;
    }
  };
  while (p < end) {
    const uint8_t both = *p++;
    size_t count = both >> 4, len = both & 15;
    if (count == 15 && !more(&count)) return false;
    if (count > static_cast<size_t>(end - p) || count > n - at) return false;
    std::memcpy(out + at, p, count);
    p += count;
    at += count;
    if (p == end) return at == n;
    if (end - p < 2) return false;
    const size_t dist = static_cast<size_t>(p[0] | p[1] << 8);
    p += 2;
    if (len == 15 && !more(&len)) return false;
    len += kMin;
    if (dist == 0 || dist > at || len > n - at) return false;
    uint8_t* to = out + at;
    const uint8_t* src = to - dist;
    if (dist >= len) std::memcpy(to, src, len);
    else
      for (size_t i = 0; i < len; ++i) to[i] = src[i];
    at += len;
  }
  return false;
}

// ---- SHA-256 ---------------------------------------------------------------------------------

namespace {
constexpr uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
inline uint32_t Rot(uint32_t x, int n) { return x >> n | x << (32 - n); }
}  // namespace

void Wipe(void* p, size_t n) {
  volatile uint8_t* v = static_cast<volatile uint8_t*>(p);
  while (n--) *v++ = 0;
}

Sha256::Sha256(bool secret)
    : h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}, secret_(secret) {}
Sha256::~Sha256() {
  if (secret_) Wipe(h_, sizeof h_), Wipe(buf_, sizeof buf_);
}

void Sha256::Block(const uint8_t* p) {
  uint32_t w[64];
  for (int i = 0; i < 16; ++i) w[i] = __builtin_bswap32(Load32(p + i * 4));
  for (int i = 16; i < 64; ++i) {
    const uint32_t a = w[i - 15], b = w[i - 2];
    w[i] = w[i - 16] + (Rot(a, 7) ^ Rot(a, 18) ^ a >> 3) + w[i - 7] + (Rot(b, 17) ^ Rot(b, 19) ^ b >> 10);
  }
  uint32_t s[8];
  std::memcpy(s, h_, sizeof s);
  for (int i = 0; i < 64; ++i) {
    const uint32_t t1 = s[7] + (Rot(s[4], 6) ^ Rot(s[4], 11) ^ Rot(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + kRound[i] + w[i];
    const uint32_t t2 = (Rot(s[0], 2) ^ Rot(s[0], 13) ^ Rot(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
    for (int k = 7; k > 0; --k) s[k] = s[k - 1];
    s[4] += t1;
    s[0] = t1 + t2;
  }
  for (int i = 0; i < 8; ++i) h_[i] += s[i];
  if (secret_) Wipe(w, sizeof w), Wipe(s, sizeof s);  // (the first 16 words of w are the block itself)
}

void Sha256::Add(const void* data, size_t n) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  size_t have = n_ % 64;
  n_ += n;
  if (have) {
    const size_t k = n < 64 - have ? n : 64 - have;
    std::memcpy(buf_ + have, p, k);
    p += k;
    n -= k;
    if (have + k < 64) return;
    Block(buf_);
  }
  for (; n >= 64; p += 64, n -= 64) Block(p);
  if (n) std::memcpy(buf_, p, n);
}

Digest Sha256::Done() {
  const uint64_t bits = __builtin_bswap64(n_ * 8);
  static constexpr uint8_t kPad[64] = {0x80};
  Add(kPad, 1 + (119 - n_ % 64) % 64);
  Add(&bits, 8);
  Digest d;
  for (int i = 0; i < 8; ++i) {
    const uint32_t v = __builtin_bswap32(h_[i]);
    std::memcpy(d.data() + i * 4, &v, 4);
  }
  return d;
}

Digest Hmac(const Digest& key, const void* data, size_t n) {
  uint8_t in[64], outer[64];
  for (size_t i = 0; i < 64; ++i) {
    const uint8_t k = i < key.size() ? key[i] : 0;
    in[i] = k ^ 0x36;
    outer[i] = k ^ 0x5c;
  }
  // The key's two blocks, the two hashes' states after them (either pair is enough to seal a file) and the inner hash
  // are wiped before this returns (ui request 80).
  Sha256 a(true), b(true);
  a.Add(in, 64);
  a.Add(data, n);
  Digest d = a.Done();
  b.Add(outer, 64);
  b.Add(d.data(), d.size());
  const Digest seal = b.Done();
  Wipe(in, sizeof in), Wipe(outer, sizeof outer), Wipe(d.data(), d.size());
  return seal;
}

bool Same(const Digest& a, const Digest& b) {
  uint8_t x = 0;
  for (size_t i = 0; i < a.size(); ++i) x |= a[i] ^ b[i];
  return x == 0;
}

}  // namespace moho::pack
