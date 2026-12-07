// (ground_paint.h)
#include "ground_paint.h"

#include <cmath>
#include <cstring>

#include "core/pack.h"
#include "dds.h"
#include "scmap.h"

namespace render {

namespace {

constexpr char kMagic[8] = {'M', 'O', 'H', 'O', 'P', 'N', 'T', '1'};

void Put32(std::string* out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out->push_back(static_cast<char>(v >> (8 * i) & 0xff));
}

uint32_t Get32(std::string_view file, size_t at) {
  uint32_t v = 0;
  for (size_t i = 0; i < 4; ++i) v |= static_cast<uint32_t>(static_cast<uint8_t>(file[at + i])) << (8 * i);
  return v;
}

// Where a pixel of `to` lies among `from` samples of the same length: the two it is between, and how far it is to the second.
struct Between {
  size_t a, b;
  float t;
};
std::vector<Between> Steps(int to, int from) {
  std::vector<Between> out(static_cast<size_t>(to));
  for (int i = 0; i < to; ++i) {
    const float at = std::clamp((static_cast<float>(i) + 0.5f) * static_cast<float>(from) / static_cast<float>(to) - 0.5f, 0.0f, static_cast<float>(from - 1));
    const int a = static_cast<int>(at);
    out[static_cast<size_t>(i)] = {static_cast<size_t>(a), static_cast<size_t>(std::min(a + 1, from - 1)), at - static_cast<float>(a)};
  }
  return out;
}

}  // namespace

void GroundPaint::Begin(int mapWidth, int mapHeight) {
  per = std::max(mapWidth, mapHeight) > 1024 ? 1 : 2;
  width = mapWidth * per;
  height = mapHeight * per;
  layers = {};
}

bool GroundPaint::Empty() const {
  for (const Layer& l : layers)
    if (std::any_of(l.cover.begin(), l.cover.end(), [](uint8_t c) { return c != 0; })) return false;
  return true;
}

std::string GroundPaint::Write() const {
  std::string out(kMagic, sizeof kMagic);
  uint32_t which = 0;
  std::vector<uint8_t> planes, packed;
  for (size_t n = 1; n < layers.size(); ++n) {
    const Layer& l = layers[n];
    if (std::none_of(l.cover.begin(), l.cover.end(), [](uint8_t c) { return c != 0; })) continue;
    which |= 1u << n;
    planes.insert(planes.end(), l.value.begin(), l.value.end());
    planes.insert(planes.end(), l.cover.begin(), l.cover.end());
  }
  Put32(&out, static_cast<uint32_t>(width));
  Put32(&out, static_cast<uint32_t>(height));
  Put32(&out, which);
  if (!planes.empty()) moho::pack::Pack(planes.data(), planes.size(), &packed);
  out.append(packed.begin(), packed.end());
  return out;
}

bool GroundPaint::Read(std::string_view file, std::string* why) {
  constexpr size_t kHead = sizeof kMagic + 12;
  if (file.size() < kHead || std::memcmp(file.data(), kMagic, sizeof kMagic) != 0) return *why = "not a map's paint", false;
  if (Get32(file, 8) != static_cast<uint32_t>(width) || Get32(file, 12) != static_cast<uint32_t>(height)) return *why = "made for a map of another size", false;
  const uint32_t which = Get32(file, 16);
  size_t count = 0;
  for (size_t n = 0; n < 32; ++n) count += which >> n & 1;
  if (which & ~0x1feu) return *why = "it names a layer there is not", false;
  const size_t area = All().Area();
  std::vector<uint8_t> planes(2 * area * count);
  if (count && !moho::pack::Unpack(reinterpret_cast<const uint8_t*>(file.data()) + kHead, file.size() - kHead, planes.data(), planes.size())) return *why = "damaged", false;
  layers = {};
  auto at = planes.begin();
  for (size_t n = 1; n < layers.size(); ++n) {
    if (!(which >> n & 1)) continue;
    for (std::vector<uint8_t>* plane : {&layers[n].value, &layers[n].cover}) {
      plane->assign(at, at + static_cast<ptrdiff_t>(area));
      at += static_cast<ptrdiff_t>(area);
    }
  }
  return true;
}

void PaintedMasks::Begin(const MapData& map, const GroundPaint& paint) {
  std::array<DdsImage, 2> image;
  std::array<std::vector<uint8_t>, 2> decoded;
  width = paint.width;
  height = paint.height;
  for (size_t k = 0; k < 2; ++k) {
    std::string why;
    if (!ParseDds(k ? map.maskHigh : map.maskLow, &image[k], &why) || !DecodeRgba(image[k], 0, &decoded[k])) {
      decoded[k].clear();  // (none: no layer of it shows, as the ground draws it)
      continue;
    }
    width = std::max(width, image[k].width);
    height = std::max(height, image[k].height);
  }
  for (size_t k = 0; k < 2; ++k) {
    std::vector<uint8_t>& own = own_[k];
    if (decoded[k].empty()) {
      own.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
    } else if (image[k].width == width && image[k].height == height) {
      own = std::move(decoded[k]);
    } else {
      own.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
      const std::vector<Between> across = Steps(width, image[k].width), down = Steps(height, image[k].height);
      const size_t pitch = static_cast<size_t>(image[k].width) * 4;
      uint8_t* to = own.data();
      for (const Between& z : down) {
        const uint8_t *upper = decoded[k].data() + z.a * pitch, *lower = decoded[k].data() + z.b * pitch;
        for (const Between& x : across)
          for (size_t c = 0; c < 4; ++c) {
            const float u = static_cast<float>(upper[x.a * 4 + c]) * (1 - x.t) + static_cast<float>(upper[x.b * 4 + c]) * x.t;
            const float l = static_cast<float>(lower[x.a * 4 + c]) * (1 - x.t) + static_cast<float>(lower[x.b * 4 + c]) * x.t;
            *to++ = static_cast<uint8_t>(u * (1 - z.t) + l * z.t + 0.5f);
          }
      }
    }
    pixels[k] = own;
  }
}

PaintRect PaintedMasks::Lay(const GroundPaint& paint, const PaintRect& samples) {
  if (!Open() || samples.Empty() || paint.width <= 0) return {};
  // (the pixels those samples reach: one further each way where the paint is the coarser)
  auto first = [](int s, int to, int from) { return std::max(0, static_cast<int>(static_cast<int64_t>(s - 1) * to / from)); };
  auto last = [](int s, int to, int from) { return std::min(to - 1, static_cast<int>(static_cast<int64_t>(s + 2) * to / from)); };
  const PaintRect r{first(samples.x0, width, paint.width), first(samples.z0, height, paint.height), last(samples.x1, width, paint.width), last(samples.z1, height, paint.height)};
  if (r.Empty()) return r;
  const std::vector<Between> across = Steps(width, paint.width), down = Steps(height, paint.height);
  const size_t pitch = static_cast<size_t>(paint.width);
  for (int z = r.z0; z <= r.z1; ++z) {
    const size_t row = (static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(r.x0)) * 4, bytes = static_cast<size_t>(r.Across()) * 4;
    for (size_t k = 0; k < 2; ++k) std::memcpy(pixels[k].data() + row, own_[k].data() + row, bytes);
    const Between& v = down[static_cast<size_t>(z)];
    for (size_t n = 1; n < paint.layers.size(); ++n) {
      const GroundPaint::Layer& l = paint.layers[n];
      if (l.cover.empty()) continue;
      uint8_t* to = pixels[(n - 1) / 4].data() + row + (n - 1) % 4;
      for (int x = r.x0; x <= r.x1; ++x, to += 4) {
        const Between& u = across[static_cast<size_t>(x)];
        auto read = [&](const std::vector<uint8_t>& plane) {
          const uint8_t *a = plane.data() + v.a * pitch, *b = plane.data() + v.b * pitch;
          return ((static_cast<float>(a[u.a]) * (1 - u.t) + static_cast<float>(a[u.b]) * u.t) * (1 - v.t) + (static_cast<float>(b[u.a]) * (1 - u.t) + static_cast<float>(b[u.b]) * u.t) * v.t) / 255;
        };
        const float cover = read(l.cover);
        if (cover <= 0) continue;
        // (a mask's upper half is the layer's weight: the shader's mask * 2 - 1. No weight at all: 127, which is just under it)
        const float own = std::max(static_cast<float>(*to) / 255 * 2 - 1, 0.0f);
        *to = static_cast<uint8_t>(127.5f + 127.5f * std::clamp(own * (1 - cover) + read(l.value), 0.0f, 1.0f));
      }
    }
  }
  return r;
}

std::string PaintedMasks::Dds(bool second) const {
  std::string out = "DDS ";
  auto put = [&out](std::initializer_list<uint32_t> values) {
    for (const uint32_t v : values) Put32(&out, v);
  };
  put({124, 0x100f, static_cast<uint32_t>(height), static_cast<uint32_t>(width), static_cast<uint32_t>(width) * 4, 0, 1});
  out.append(11 * 4, '\0');
  put({32, 0x41, 0, 32, 0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000, 0x1000, 0, 0, 0, 0});
  const std::vector<uint8_t>& from = pixels[second];
  const size_t head = out.size();
  out.resize(head + from.size());
  for (size_t i = 0; i < from.size(); ++i) out[head + i] = static_cast<char>(from[i % 4 == 0 ? i + 2 : i % 4 == 2 ? i - 2 : i]);
  return out;
}

}  // namespace render
