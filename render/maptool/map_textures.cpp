// (map_textures.h)
#include "map_textures.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../dds.h"
#include "draw/bc7.h"
#include "picture_file.h"

namespace maptool {

bool DdsPixels(const std::string& dds, int most, std::vector<uint8_t>* out, int* width, int* height) {
  render::DdsImage image;
  std::string why;
  if (!render::ParseDds(dds, &image, &why) || image.cube) return false;
  const bool bc7 = image.format == render::gfx::Format::BC7;
  while (image.mips > 1 && std::max(image.width, image.height) > most) {
    const size_t w = static_cast<size_t>(image.width), h = static_cast<size_t>(image.height);
    const size_t size = render::gfx::IsBlockCompressed(image.format) ? (w + 3) / 4 * ((h + 3) / 4) * static_cast<size_t>(render::gfx::BytesPerPixelOrBlock(image.format)) : w * h * static_cast<size_t>(render::gfx::BytesPerPixelOrBlock(image.format));
    if (size >= image.dataSize) return false;
    image.data += size, image.dataSize -= size;
    image.width = std::max(image.width / 2, 1), image.height = std::max(image.height / 2, 1), --image.mips;
  }
  if (width) *width = image.width, *height = image.height;
  if (!bc7) return render::DecodeRgba(image, 0, out);
  if (static_cast<size_t>((image.width + 3) / 4) * static_cast<size_t>((image.height + 3) / 4) * 16 > image.dataSize) return false;
  std::vector<uint32_t> texels(static_cast<size_t>(image.width) * static_cast<size_t>(image.height));
  moho::ui::DecodeBc7(image.data, image.width, image.height, texels.data());
  out->clear();
  for (const uint32_t t : texels)
    for (const int shift : {16, 8, 0, 24}) out->push_back(static_cast<uint8_t>(t >> shift));
  return true;
}

namespace {

// About 512 wide: fine enough that a stone and the grass beside it are two colours.
bool Pixels(const std::string& dds, std::vector<uint8_t>* out, int* width = nullptr, int* height = nullptr) { return DdsPixels(dds, 512, out, width, height); }

struct Point {
  float at[4];  // which colour it is counts more than how bright: the three's shares of their sum, then a little of the brightness
  float color[3];
};

float Far(const float a[4], const float b[4]) {
  float sum = 0;
  for (int k = 0; k < 4; ++k) sum += (a[k] - b[k]) * (a[k] - b[k]);
  return sum;
}

}  // namespace

std::vector<TextureColour> MainColours(const std::string& dds) {
  std::vector<uint8_t> rgba;
  if (!Pixels(dds, &rgba)) return {};
  std::vector<Point> points;
  const size_t step = std::max<size_t>(rgba.size() / 4 / 20000, 1);
  for (size_t i = 0; i + 3 < rgba.size(); i += 4 * step) {
    Point p;
    for (size_t k = 0; k < 3; ++k) p.color[k] = static_cast<float>(rgba[i + k]) / 255;
    const float sum = p.color[0] + p.color[1] + p.color[2];
    for (size_t k = 0; k < 3; ++k) p.at[k] = p.color[k] / (sum + 0.02f);
    p.at[3] = sum / 3 * 0.12f;
    points.push_back(p);
  }
  if (points.empty()) return {};
  // (each first middle the point farthest from the middles before it, without the farthest few: a lone texel is no colour)
  std::vector<Point> middles = {points[points.size() / 2]};
  std::vector<float> far(points.size());
  while (middles.size() < 6) {
    for (size_t i = 0; i < points.size(); ++i) {
      far[i] = 1e9f;
      for (const Point& m : middles) far[i] = std::min(far[i], Far(points[i].at, m.at));
    }
    std::vector<size_t> order(points.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    const size_t nth = order.size() / 50;
    std::nth_element(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(nth), order.end(), [&](size_t a, size_t b) { return far[a] > far[b] || (far[a] == far[b] && a < b); });
    if (far[order[nth]] < 4e-4f) break;
    middles.push_back(points[order[nth]]);
  }
  std::vector<size_t> count;
  for (int round = 0; round < 12; ++round) {
    std::vector<Point> sums(middles.size(), Point{});
    count.assign(middles.size(), 0);
    for (const Point& p : points) {
      size_t best = 0;
      for (size_t m = 1; m < middles.size(); ++m)
        if (Far(p.at, middles[m].at) < Far(p.at, middles[best].at)) best = m;
      for (int k = 0; k < 4; ++k) sums[best].at[k] += p.at[k];
      for (int k = 0; k < 3; ++k) sums[best].color[k] += p.color[k];
      ++count[best];
    }
    for (size_t m = 0; m < middles.size(); ++m) {
      if (!count[m]) continue;
      for (int k = 0; k < 4; ++k) middles[m].at[k] = sums[m].at[k] / static_cast<float>(count[m]);
      for (int k = 0; k < 3; ++k) middles[m].color[k] = sums[m].color[k] / static_cast<float>(count[m]);
    }
  }
  std::vector<TextureColour> out;
  for (size_t m = 0; m < middles.size(); ++m)
    if (count[m]) out.push_back({{middles[m].color[0], middles[m].color[1], middles[m].color[2]}, static_cast<float>(count[m]) / static_cast<float>(points.size())});
  std::sort(out.begin(), out.end(), [](const TextureColour& a, const TextureColour& b) { return a.share > b.share; });
  return out;
}

bool TextureColours::At(const std::string& path, const std::function<std::string(const std::string&)>& read, float u, float v, float out[3]) {
  auto it = pictures_.find(path);
  if (it == pictures_.end()) {
    if (pictures_.size() >= 24) pictures_.clear();
    it = pictures_.emplace(path, Picture()).first;
    Picture& p = it->second;
    if (!Pixels(read(path), &p.rgba, &p.width, &p.height)) p = Picture();
  }
  const Picture& p = it->second;
  if (p.width < 1 || p.rgba.size() < static_cast<size_t>(p.width) * static_cast<size_t>(p.height) * 4) return false;
  const int x = std::clamp(static_cast<int>((u - std::floor(u)) * static_cast<float>(p.width)), 0, p.width - 1), y = std::clamp(static_cast<int>((v - std::floor(v)) * static_cast<float>(p.height)), 0, p.height - 1);
  const size_t at = (static_cast<size_t>(y) * static_cast<size_t>(p.width) + static_cast<size_t>(x)) * 4;
  for (size_t k = 0; k < 3; ++k) out[k] = static_cast<float>(p.rgba[at + k]) / 255;
  return true;
}

std::map<std::string, render::LayerLook> ReadMaterials(const std::string& folder) {
  std::map<std::string, render::LayerLook> out;
  std::error_code error;
  for (auto it = std::filesystem::directory_iterator(folder, error); !error && it != std::filesystem::directory_iterator(); it.increment(error)) {
    const auto& entry = *it;
    if (entry.path().extension() != ".json") continue;
    std::ifstream in(entry.path(), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    render::JsonValue json;
    std::string why;
    if (!render::ReadJson(text, &json, &why)) continue;
    const render::LayerLook look = render::ReadLayerLook(json);
    if (const std::string name = NameOf(entry.path().stem()); !look.material.empty() && !name.empty()) out[name] = look;
  }
  return out;
}

}  // namespace maptool
