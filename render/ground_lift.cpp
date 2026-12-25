// (ground_lift.h)
#include "ground_lift.h"

#include <algorithm>
#include <cmath>

namespace render {

namespace {
constexpr float kHighCell = 8;    // world units
constexpr int kHighReach = 4;     // cells: how far round a place the highest is looked for; the softening reaches no farther
constexpr float kFlying = 12;     // world units over the ground from which all of the soft lift counts
constexpr float kLevelFade = 5;   // world units round a building
constexpr float kLevelLeast = 0.1f;  // world units: a smaller change is left

float Smooth(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

// (one way of the grid at a time: `most` the highest within r cells, else the mean)
void Along(std::vector<float>* v, int w, int h, int r, bool rows, bool most) {
  const std::vector<float> from = *v;
  for (int z = 0; z < h; ++z)
    for (int x = 0; x < w; ++x) {
      float best = -1e30f, sum = 0;
      for (int i = -r; i <= r; ++i) {
        const int sx = rows ? std::clamp(x + i, 0, w - 1) : x, sz = rows ? z : std::clamp(z + i, 0, h - 1);
        const float f = from[static_cast<size_t>(sz) * static_cast<size_t>(w) + static_cast<size_t>(sx)];
        best = std::max(best, f);
        sum += f;
      }
      (*v)[static_cast<size_t>(z) * static_cast<size_t>(w) + static_cast<size_t>(x)] = most ? best : sum / static_cast<float>(2 * r + 1);
    }
}
}  // namespace

void GroundLift::Begin(const MapData* map, std::vector<int16_t> differences) {
  *this = GroundLift();
  if (differences.size() != map->heights.size() || std::all_of(differences.begin(), differences.end(), [](int16_t d) { return d == 0; })) return;
  map_ = map;
  begun_ = std::move(differences);
  Reset();
  highX_ = static_cast<int>(std::ceil(static_cast<float>(map->width) / kHighCell)) + 1;
  highZ_ = static_cast<int>(std::ceil(static_cast<float>(map->height) / kHighCell)) + 1;
  high_.assign(static_cast<size_t>(highX_) * static_cast<size_t>(highZ_), -1e30f);
  // (each cell the highest of the vertices its tent reaches, so that between two cells it is not under the ground either)
  for (int z = 0; z <= map->height; ++z)
    for (int x = 0; x <= map->width; ++x) {
      const float d = static_cast<float>(now_[Index(x, z)]) * map->heightScale;
      const int cx = static_cast<int>(static_cast<float>(x) / kHighCell), cz = static_cast<int>(static_cast<float>(z) / kHighCell);
      for (int j = cz; j <= std::min(cz + 1, highZ_ - 1); ++j)
        for (int i = cx; i <= std::min(cx + 1, highX_ - 1); ++i) {
          float& c = high_[static_cast<size_t>(j) * static_cast<size_t>(highX_) + static_cast<size_t>(i)];
          c = std::max(c, d);
        }
    }
  for (float& c : high_)
    if (c < -1e29f) c = 0;
  for (bool rows : {true, false}) Along(&high_, highX_, highZ_, kHighReach, rows, true);
  for (int i = 0; i < 2; ++i)
    for (bool rows : {true, false}) Along(&high_, highX_, highZ_, kHighReach / 2, rows, false);
}

void GroundLift::Reset() {
  now_ = begun_;
  built_.assign(now_.size(), 0);
}

float GroundLift::Ground(float x, float z) const {
  if (!map_ || std::isnan(x) || std::isnan(z)) return 0;  // (a script may put something at no number; a clamp lets that through, and it would be an index)
  x = std::clamp(x, 0.0f, static_cast<float>(map_->width));
  z = std::clamp(z, 0.0f, static_cast<float>(map_->height));
  const int ix = std::min(static_cast<int>(x), map_->width - 1), iz = std::min(static_cast<int>(z), map_->height - 1);
  const float tx = x - static_cast<float>(ix), tz = z - static_cast<float>(iz);
  const size_t at = Index(ix, iz), down = at + static_cast<size_t>(map_->width + 1);
  const float a = static_cast<float>(now_[at]) + static_cast<float>(now_[down] - now_[at]) * tz;
  const float b = static_cast<float>(now_[at + 1]) + static_cast<float>(now_[down + 1] - now_[at + 1]) * tz;
  return (a + (b - a) * tx) * map_->heightScale;
}

float GroundLift::At(Vec3 p) const {
  if (!map_ || std::isnan(p.x) || std::isnan(p.z)) return 0;
  const float ground = Ground(p.x, p.z);
  const float x = std::clamp(p.x, 0.0f, static_cast<float>(map_->width)), z = std::clamp(p.z, 0.0f, static_cast<float>(map_->height));
  float stands = map_->Height(x, z) - ground;  // (the simulation's ground, or the water: a ship does not fly)
  if (map_->water.present) stands = std::max(stands, map_->water.elevation);
  const float flying = Smooth((p.y - stands) / kFlying);
  if (flying <= 0) return ground;
  const float cx = x / kHighCell, cz = z / kHighCell;
  const int i = std::min(static_cast<int>(cx), highX_ - 2), j = std::min(static_cast<int>(cz), highZ_ - 2);
  const float tx = cx - static_cast<float>(i), tz = cz - static_cast<float>(j);
  const float* c = &high_[static_cast<size_t>(j) * static_cast<size_t>(highX_) + static_cast<size_t>(i)];
  const float* d = c + highX_;
  const float a = c[0] + (c[1] - c[0]) * tx, b = d[0] + (d[1] - d[0]) * tx;
  return ground + (a + (b - a) * tz - ground) * flying;
}

Quat GroundLift::Lean(float x, float z, float half, const Quat& turn, float* lift) const {
  const float nw = Ground(x - half, z - half), ne = Ground(x + half, z - half), sw = Ground(x - half, z + half), se = Ground(x + half, z + half);
  *lift = (nw + ne + sw + se) * 0.25f;
  const float gx = (ne + se - nw - sw) / (4 * half), gz = (sw + se - nw - ne) / (4 * half);
  const Vec3 up = Rotate(turn, {0, 1, 0});
  if (up.y < 0.2f || (std::fabs(gx) < 1e-4f && std::fabs(gz) < 1e-4f)) return turn;
  // (its up as the slope it stands on, the raised ground's slope added: the shortest turn from the one to the other)
  const Vec3 to = Normalize({up.x / up.y - gx, 1, up.z / up.y - gz}), axis = Cross(up, to);
  Quat q{axis.x, axis.y, axis.z, 1 + Dot(up, to)};
  const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  q = {q.x / l, q.y / l, q.z / l, q.w / l};
  return Mul(q, turn);
}

bool GroundLift::Level(Vec3 middle, Vec3 across, Vec3 along, float halfAcross, float halfAlong, Change* out) {
  if (!map_) return false;
  const float level = Ground(middle.x, middle.z) / map_->heightScale;
  const float reachX = std::fabs(across.x) * halfAcross + std::fabs(along.x) * halfAlong + kLevelFade;
  const float reachZ = std::fabs(across.z) * halfAcross + std::fabs(along.z) * halfAlong + kLevelFade;
  Change& c = *out;
  c.x0 = std::max(static_cast<int>(std::floor(middle.x - reachX)), 0);
  c.z0 = std::max(static_cast<int>(std::floor(middle.z - reachZ)), 0);
  c.x1 = std::min(static_cast<int>(std::ceil(middle.x + reachX)), map_->width);
  c.z1 = std::min(static_cast<int>(std::ceil(middle.z + reachZ)), map_->height);
  if (c.x0 > c.x1 || c.z0 > c.z1) return false;
  c.moved.clear();
  std::vector<size_t> inside;
  int most = 0;
  for (int z = c.z0; z <= c.z1; ++z)
    for (int x = c.x0; x <= c.x1; ++x) {
      const size_t at = Index(x, z);
      const float dx = static_cast<float>(x) - middle.x, dz = static_cast<float>(z) - middle.z;
      const float a = std::max(std::fabs(dx * across.x + dz * across.z) - halfAcross, 0.0f);
      const float b = std::max(std::fabs(dx * along.x + dz * along.z) - halfAlong, 0.0f);
      const float away = std::sqrt(a * a + b * b);
      int moved = 0;
      if (!built_[at]) {
        moved = static_cast<int>(std::lround((level - static_cast<float>(now_[at])) * (1 - Smooth(away / kLevelFade))));
        // (the water is not lifted: ground is not brought under it nor out of it)
        if (map_->water.present) {
          const float h = static_cast<float>(map_->heights[at]) * map_->heightScale, to = h + static_cast<float>(moved) * map_->heightScale;
          if ((h < map_->water.elevation) != (to < map_->water.elevation)) moved = 0;
        }
        if (away <= 0) inside.push_back(at);
      }
      most = std::max(most, std::abs(moved));
      c.moved.push_back(moved);
    }
  for (size_t at : inside) built_[at] = 1;
  if (static_cast<float>(most) * map_->heightScale < kLevelLeast) return false;
  size_t i = 0;
  for (int z = c.z0; z <= c.z1; ++z)
    for (int x = c.x0; x <= c.x1; ++x, ++i) now_[Index(x, z)] = static_cast<int16_t>(std::clamp(now_[Index(x, z)] + c.moved[i], -32768, 32767));
  return true;
}

}  // namespace render
