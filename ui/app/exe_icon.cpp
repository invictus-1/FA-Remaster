// The layout is Microsoft's published one ("PE Format": the headers, the section table, the .rsrc section's tree of
// type / name / language; and the icon resources' GRPICONDIR and BITMAPINFOHEADER). Every number of the file is checked
// against the file's size before it is used: a file cut short or changed gives no icon, never a read outside it.
#include "app/exe_icon.h"

#include <optional>

#include "core/hostfs.h"

namespace moho::ui {
namespace {

struct Bytes {
  const uint8_t* data;
  size_t size;
  bool Has(size_t at, size_t count) const { return at <= size && count <= size - at; }
  uint32_t U8(size_t at) const { return Has(at, 1) ? data[at] : 0; }
  uint32_t U16(size_t at) const { return Has(at, 2) ? data[at] | data[at + 1] << 8 : 0; }
  uint32_t U32(size_t at) const { return U16(at) | U16(at + 2) << 16; }
};

struct Program {
  Bytes file;
  size_t sections = 0, sectionCount = 0;
  size_t root = 0;  // the resources' tree in the file; 0: none

  // Where an address of the loaded program lies in the file, `count` bytes of it; 0 when nowhere.
  size_t At(uint32_t address, size_t count) const {
    for (size_t i = 0; i < sectionCount; ++i) {
      const size_t s = sections + i * 40;
      const uint32_t begin = file.U32(s + 12), length = file.U32(s + 16), raw = file.U32(s + 20);
      if (address < begin || address - begin >= length || count > length - (address - begin)) continue;
      const size_t at = static_cast<size_t>(raw) + (address - begin);
      return file.Has(at, count) ? at : 0;
    }
    return 0;
  }
  // An entry of a directory of the tree (`directory`: from the tree's start): the one with the number `id`, or the
  // first one with id < 0. Its place from the tree's start, and whether it is a directory again. False: none.
  bool Entry(uint32_t directory, int id, uint32_t* to, bool* isDirectory) const {
    const size_t d = root + directory;
    if (!file.Has(d, 16)) return false;
    const size_t named = file.U16(d + 12), numbered = file.U16(d + 14);
    for (size_t i = id < 0 ? 0 : named; i < named + numbered; ++i) {
      const size_t e = d + 16 + i * 8;
      if (!file.Has(e, 8)) return false;
      if (id >= 0 && file.U32(e) != static_cast<uint32_t>(id)) continue;
      const uint32_t v = file.U32(e + 4);
      *to = v & 0x7fffffffu, *isDirectory = (v >> 31) != 0;
      return true;
    }
    return false;
  }
  // A resource's bytes: of a type, the one with the number `id` (< 0: the first), in its first language.
  bool Resource(int type, int id, Bytes* out) const {
    uint32_t at = 0;
    bool more = false;
    if (!root || !Entry(0, type, &at, &more) || !more || !Entry(at, id, &at, &more)) return false;
    if (more && (!Entry(at, -1, &at, &more) || more)) return false;
    const size_t leaf = root + at;
    if (!file.Has(leaf, 8)) return false;
    const size_t count = file.U32(leaf + 4), where = At(file.U32(leaf), count);
    if (!where || !count) return false;
    *out = {file.data + where, count};
    return true;
  }
};

bool Open(const uint8_t* data, size_t size, Program* p) {
  p->file = {data, size};
  const Bytes& f = p->file;
  if (!f.Has(0, 64) || f.U16(0) != 0x5a4d) return false;  // "MZ"
  const size_t pe = f.U32(0x3c);
  if (!f.Has(pe, 24) || f.U32(pe) != 0x4550) return false;  // "PE\0\0"
  p->sectionCount = f.U16(pe + 6);
  const size_t optional = pe + 24, kind = f.U16(optional);
  p->sections = optional + f.U16(pe + 20);
  if (!f.Has(p->sections, p->sectionCount * 40)) return false;
  const size_t directories = optional + (kind == 0x20b ? 112 : 96);  // (a 64-bit program's header is longer)
  if (f.U32(directories - 4) < 3) return false;                      // (how many there are: the resources are the third)
  p->root = p->At(f.U32(directories + 16), 16);
  return p->root != 0;
}

// One picture of an icon: a bitmap without its file header, twice as high as it is (the colours, then a mask of one bit a
// pixel), the bottom row first.
bool Picture(const Bytes& b, IconPicture* out) {
  const size_t header = b.U32(0);
  if (header < 40 || !b.Has(0, header)) return false;  // (a PNG begins with 0x474e5089)
  const uint32_t width = b.U32(4), height = b.U32(8) / 2, bits = b.U16(14);
  if (!width || !height || width > 256 || height > 256 || b.U32(16) != 0) return false;  // (0: not packed)
  if (bits != 32 && bits != 24 && bits != 8 && bits != 4) return false;
  size_t colours = 0;
  if (bits <= 8) {
    colours = b.U32(32) ? b.U32(32) : size_t{1} << bits;
    if (colours > 256) return false;
  }
  const size_t palette = header, pixels = palette + colours * 4;
  const size_t row = (width * bits + 31) / 32 * 4, maskRow = (width + 31) / 32 * 4, mask = pixels + row * height;
  if (!b.Has(pixels, row * height)) return false;
  const bool masked = b.Has(mask, maskRow * height);
  out->width = static_cast<int>(width), out->height = static_cast<int>(height);
  out->rgba.assign(size_t{width} * height * 4, 0);
  bool alpha = false;  // (a 32-bit picture whose fourth bytes are all 0 has none: its mask says what is seen)
  if (bits == 32)
    for (size_t i = 0; i < size_t{width} * height && !alpha; ++i) alpha = b.data[pixels + i * 4 + 3] != 0;
  for (uint32_t y = 0; y < height; ++y) {
    const size_t from = pixels + row * (height - 1 - y), hidden = mask + maskRow * (height - 1 - y);
    uint8_t* to = out->rgba.data() + size_t{y} * width * 4;
    for (uint32_t x = 0; x < width; ++x, to += 4) {
      size_t c = from + x * (bits / 8);
      if (bits <= 8) {
        const uint32_t n = bits == 8 ? b.data[from + x] : (b.data[from + x / 2] >> (x & 1 ? 0 : 4)) & 15;
        if (n >= colours) continue;
        c = palette + n * 4;
      }
      to[0] = b.data[c + 2], to[1] = b.data[c + 1], to[2] = b.data[c];
      if (alpha) to[3] = b.data[c + 3];
      else to[3] = masked && (b.data[hidden + x / 8] >> (7 - x % 8) & 1) ? 0 : 255;
    }
  }
  return true;
}

}  // namespace

bool ReadExeIcon(const uint8_t* file, size_t size, IconPicture* out) {
  Program p;
  Bytes group{};
  if (!Open(file, size, &p) || !p.Resource(14, -1, &group) || group.U16(2) != 1) return false;
  size_t best = 0;
  for (size_t i = 0; i < group.U16(4); ++i) {
    const size_t e = 6 + i * 14;
    if (!group.Has(e, 14)) break;
    Bytes b{};
    if (!p.Resource(3, static_cast<int>(group.U16(e + 12)), &b)) continue;
    // (its size and colours as the picture itself says; the group's own list writes 256 as 0)
    const size_t rank = b.U32(0) >= 40 && b.U32(4) <= 256 ? size_t{b.U32(4)} * 64 + b.U16(14) : 0;
    IconPicture made;
    if (rank > best && Picture(b, &made)) best = rank, *out = std::move(made);
  }
  return best != 0;
}

bool ReadExeIcon(const std::string& path, IconPicture* out) {
  const std::optional<std::string> file = hostfs::ReadFile(path);
  return file && ReadExeIcon(reinterpret_cast<const uint8_t*>(file->data()), file->size(), out);
}

}  // namespace moho::ui
