// Packing and sealing for the saved games (core/sim_heap.cpp, docs/save-load.md): a fast byte-matching packer and
// SHA-256 with its keyed form (FIPS 180-4, RFC 2104). No state, any thread.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace moho::pack {

// `out` is replaced by the packed bytes (they can be a little more than n when nothing repeats).
void Pack(const uint8_t* in, size_t n, std::vector<uint8_t>* out);
// Unpacks exactly n bytes into `out`; false when the packed bytes do not give that (nothing outside is touched).
bool Unpack(const uint8_t* in, size_t size, uint8_t* out, size_t n);

using Digest = std::array<uint8_t, 32>;
// Zeroes n bytes in a way the compiler may not leave out (for a key and what is worked out from it: a crash or freeze
// dump holds the stacks, and a dump goes into a problem report).
void Wipe(void* p, size_t n);
class Sha256 {
 public:
  // secret: what it hashes is a key's; its working values are wiped after every block and it wipes itself when it goes.
  explicit Sha256(bool secret = false);
  ~Sha256();
  void Add(const void* data, size_t n);
  Digest Done();  // (once)

 private:
  void Block(const uint8_t* p);
  uint32_t h_[8];
  uint8_t buf_[64];
  uint64_t n_ = 0;
  bool secret_;
};
Digest Hmac(const Digest& key, const void* data, size_t n);  // (nothing of the key stays in memory behind it)
bool Same(const Digest& a, const Digest& b);  // (takes the same time wherever they differ)

}  // namespace moho::pack
