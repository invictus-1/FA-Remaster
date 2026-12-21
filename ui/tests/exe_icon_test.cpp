// The icon of a Windows program file read without Windows (ui/app/exe_icon.h), from a small program file made up here:
// the largest picture taken, its colours and what is seen of it, and no read outside a file that is cut short or changed.
//   exe_icon_test [<a program file> <out.ppm>]   (a real one's icon written as a picture, to be looked at)
// Built by hand (it needs src/core/hostfs.cpp and ui/app/exe_icon.cpp); with -fsanitize=address,undefined a read outside
// stops it. Prints "ok ..." / "FAIL ..." lines and ends with "exe_icon_test: <n> failed".
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "app/exe_icon.h"

using namespace moho::ui;
using File = std::vector<uint8_t>;

namespace {

int failed = 0;
void Check(const std::string& what, bool ok) {
  if (!ok) ++failed;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}
void P16(File& f, size_t at, uint32_t v) { f[at] = v & 255, f[at + 1] = v >> 8 & 255; }
void P32(File& f, size_t at, uint32_t v) { P16(f, at, v & 0xffff), P16(f, at + 2, v >> 16); }
void Add32(File& f, uint32_t v) { f.resize(f.size() + 4), P32(f, f.size() - 4, v); }

File Header(int side, int bits, int colours) {
  File b(40, 0);
  P32(b, 0, 40), P32(b, 4, side), P32(b, 8, side * 2), P16(b, 12, 1), P16(b, 14, bits), P32(b, 32, colours);
  return b;
}
// 4 x 4, two colours of a palette, its first (top left) pixel hidden by the mask
File Small() {
  File b = Header(4, 8, 2);
  Add32(b, 0x00102030), Add32(b, 0x00405060);  // (blue lowest: 0x10 is red)
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 4; ++x) b.push_back(x == 3);
  for (int y = 0; y < 4; ++y) Add32(b, y == 3 ? 0x80 : 0);  // (the bottom row first)
  return b;
}
// 8 x 8 with a transparency of its own
File Large() {
  File b = Header(8, 32, 0);
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x) Add32(b, uint32_t(0x80 + y) << 24 | uint32_t(x) << 16 | uint32_t(y) << 8 | 7);
  b.resize(b.size() + 8 * 4, 0);
  return b;
}
File Png() { return {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13}; }

// A program file with one section, its resources: a group (type 14) that names the pictures (type 3, numbers 1..).
File Program(const std::vector<File>& pictures, bool wide) {
  const uint32_t address = 0x3000, raw = 0x200;
  File r(16 + 2 * 8, 0);  // the tree's first level: the types 3 and 14
  P16(r, 14, 2);
  auto directory = [&](size_t entries) { const size_t at = r.size(); r.resize(at + 16 + entries * 8, 0), P16(r, at + 14, uint32_t(entries)); return at; };
  auto resource = [&](size_t entry, const File& bytes) {  // (one language, then the leaf, then the bytes)
    const size_t language = directory(1), leaf = r.size();
    P32(r, entry + 4, uint32_t(language) | 0x80000000u);
    P32(r, language + 16, 1033), P32(r, language + 20, uint32_t(leaf));
    r.resize(leaf + 16, 0), P32(r, leaf, address + uint32_t(leaf) + 16), P32(r, leaf + 4, uint32_t(bytes.size()));
    r.insert(r.end(), bytes.begin(), bytes.end());
    while (r.size() % 4) r.push_back(0);
  };
  const size_t icons = directory(pictures.size());
  P32(r, 16, 3), P32(r, 20, uint32_t(icons) | 0x80000000u);
  File group(6 + 14 * pictures.size(), 0);
  P16(group, 2, 1), P16(group, 4, uint32_t(pictures.size()));
  for (size_t i = 0; i < pictures.size(); ++i) {
    P32(r, icons + 16 + i * 8, uint32_t(i) + 1), P16(group, 6 + i * 14 + 12, uint32_t(i) + 1);
    resource(icons + 16 + i * 8, pictures[i]);
  }
  const size_t groups = directory(1);
  P32(r, 24, 14), P32(r, 28, uint32_t(groups) | 0x80000000u), P32(r, groups + 16, 101);
  resource(groups + 16, group);

  File f(raw, 0);
  const uint32_t optional = wide ? 240 : 224, o = 0x40 + 24;
  P16(f, 0, 0x5a4d), P32(f, 0x3c, 0x40), P32(f, 0x40, 0x4550), P16(f, 0x46, 1), P16(f, 0x40 + 20, optional);
  P16(f, o, wide ? 0x20b : 0x10b), P32(f, o + (wide ? 108 : 92), 16), P32(f, o + (wide ? 112 : 96) + 16, address);
  const size_t s = o + optional;
  P32(f, s + 8, uint32_t(r.size())), P32(f, s + 12, address), P32(f, s + 16, uint32_t(r.size())), P32(f, s + 20, raw);
  f.insert(f.end(), r.begin(), r.end());
  return f;
}
bool Read(const File& f, IconPicture* out) {
  const File exact(f);  // (a buffer of just that size: a read past its end is a read outside)
  return ReadExeIcon(exact.data(), exact.size(), out);
}
bool Is(const IconPicture& p, int x, int y, int r, int g, int b, int a) {
  const uint8_t* c = &p.rgba[size_t(y * p.width + x) * 4];
  return c[0] == r && c[1] == g && c[2] == b && c[3] == a;
}

}  // namespace

int main(int argc, char** argv) {
  for (bool wide : {false, true}) {
    const std::string kind = wide ? "a 64-bit program: " : "a 32-bit program: ";
    IconPicture p;
    Check(kind + "the largest picture of three, a PNG passed over", Read(Program({Small(), Large(), Png()}, wide), &p) && p.width == 8 && p.height == 8);
    Check(kind + "its colours, the top row first, its own transparency", p.width == 8 && Is(p, 5, 0, 5, 7, 7, 0x87) && Is(p, 2, 7, 2, 0, 7, 0x80));
  }
  IconPicture p;
  Check("a picture of a palette", Read(Program({Small()}, false), &p) && p.width == 4 && Is(p, 3, 0, 0x40, 0x50, 0x60, 255) && Is(p, 1, 3, 0x10, 0x20, 0x30, 255));
  Check("the mask hides its first pixel alone", p.width == 4 && p.rgba[3] == 0 && p.rgba[7] == 255 && p.rgba[4 * 4 * 3 + 3] == 255);
  Check("only a PNG: no icon", !Read(Program({Png()}, false), &p));
  Check("no program file: no icon", !Read(File(200, 'x'), &p) && !Read({}, &p) && !ReadExeIcon(std::string("no such file.exe"), &p));

  const File whole = Program({Small(), Large(), Png()}, false);
  size_t read = 0;
  for (size_t n = 0; n < whole.size(); ++n) read += Read(File(whole.begin(), whole.begin() + ptrdiff_t(n)), &p);
  std::printf("     cut short at every length: %zu of %zu still gave a picture\n", read, whole.size());
  std::mt19937 random(7);
  for (int i = 0; i < 200000; ++i) {
    File f = whole;
    for (int k = 0; k < 1 + i % 4; ++k) f[random() % f.size()] = uint8_t(random());
    if (Read(f, &p)) ++read;
  }
  Check("200,000 files with changed bytes and every shorter one: read without a fault", true);
  if (argc > 2) {
    const bool ok = ReadExeIcon(std::string(argv[1]), &p);
    std::printf("     %s: %s %d x %d\n", argv[1], ok ? "icon" : "NO ICON", p.width, p.height);
    if (std::FILE* f = ok ? std::fopen(argv[2], "wb") : nullptr) {
      std::fprintf(f, "P6 %d %d 255\n", p.width, p.height);
      for (size_t i = 0; i < p.rgba.size(); i += 4)
        for (int c = 0; c < 3; ++c) std::fputc((p.rgba[i + size_t(c)] * p.rgba[i + 3] + 128 * (255 - p.rgba[i + 3])) / 255, f);
      std::fclose(f);
    }
  }
  std::printf("exe_icon_test: %d failed\n", failed);
  return failed != 0;
}
