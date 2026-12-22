#include "above_map.h"

#include <cmath>

namespace render {

bool AboveMap::Place(const View& view, float x, float z, float half, float ceiling) {
  if (!map_) {
    gfx::TargetDesc td;
    td.width = td.height = kSize;
    td.format = gfx::Format::D32;
    map_ = device_->CreateTarget(td);
    have_ = false;
    if (!map_) return false;
  }
  const float reach = half * 1.12f, texel = 2 * reach / kSize;  // (a margin: it serves while the camera moves a little)
  ++age_;
  const float middleX = cornerX + side * 0.5f, middleZ = cornerZ + side * 0.5f;
  draws_ = !have_ || age_ >= every || std::fabs(side - 2 * reach) > 0.01f || std::fabs(x - middleX) > reach - half || std::fabs(z - middleZ) > reach - half;
  if (!draws_) return true;
  // in whole texels, so that what stands still keeps its outline
  x = std::floor(x / texel) * texel, z = std::floor(z / texel) * texel;
  cornerX = x - reach, cornerZ = z - reach, side = 2 * reach;
  from = ceiling + 40, depth = from + 200;  // (down to 200 under the ground's zero)
  const Vec3 right{1, 0, 0}, up{0, 0, -1}, back{0, 1, 0};
  // orthographic, reversed depth, as the sun's cascades (shadows.cpp)
  const Mat4 projection = {{{1 / reach, 0, 0, 0}, {0, 1 / reach, 0, 0}, {0, 0, 1 / depth, 1}, {0, 0, 0, 1}}};
  view_ = view;
  view_.SetMatrix(projection * Mat4::View(Vec3{x, from, z}, right, up, back));
  view_.coveredHalf = 0;
  view_.reach = 0;
  view_.hasCarrier = false;
  view_.leastPixels = 2;  // (what is small on the screen still stands over the ground there)
  return true;
}

void AboveMap::Refresh(const View& view) {
  const Mat4 looking = view_.constants.viewProj;
  view_.constants = view.constants;
  view_.constants.viewProj = looking;
  view_.constants.shadowsOn = 0;
  view_.constants.viewport[0] = view_.constants.viewport[1] = static_cast<float>(kSize);
  view_.constants.viewport[2] = view_.constants.viewport[3] = 1.0f / static_cast<float>(kSize);
}

}  // namespace render
