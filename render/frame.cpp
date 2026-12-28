#include "frame.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "linalg.h"

namespace render {

void BlendUnits(const FrameUnit* a, size_t countA, const FrameUnit* b, size_t countB, float t, std::vector<FrameUnit>* out,
                uint32_t nextBoneOffset, float farStep) {
  out->clear();
  out->reserve(countA);
  size_t j = 0;
  for (size_t i = 0; i < countA; ++i) {
    FrameUnit u = a[i];
    u.nextFirstBone = u.firstBone;
    u.nextBoneCount = u.boneCount;
    u.treads[0] = u.scroll[0];
    u.treads[1] = u.scroll[1];
    if (b && t > 0) {
      while (j < countB && b[j].id < u.id) ++j;
      if (j < countB && b[j].id == u.id && b[j].blueprint == u.blueprint) {
        const FrameUnit& v = b[j];
        float step2 = 0;
        for (int k = 0; k < 3; ++k) step2 += (v.position[k] - u.position[k]) * (v.position[k] - u.position[k]);
        if (farStep > 0 && step2 > farStep * farStep) {
          // (far step) set there, not moved there: as in `a` until the middle of the beat, then as in `b`
          if (t >= 0.5f) {
            const float treads[2] = {v.scroll[0], v.scroll[1]};
            u = v;
            u.firstBone = u.nextFirstBone = v.firstBone + nextBoneOffset;
            u.nextBoneCount = v.boneCount;
            u.treads[0] = treads[0];
            u.treads[1] = treads[1];
          }
          out->push_back(u);
          continue;
        }
        for (int k = 0; k < 3; ++k) u.position[k] += (v.position[k] - u.position[k]) * t;
        Quat q = Nlerp({u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]},
                       {v.orientation[0], v.orientation[1], v.orientation[2], v.orientation[3]}, t);
        u.orientation[0] = q.x;
        u.orientation[1] = q.y;
        u.orientation[2] = q.z;
        u.orientation[3] = q.w;
        u.fractionComplete += (v.fractionComplete - u.fractionComplete) * t;
        u.health += (v.health - u.health) * t;
        if (v.charge > u.charge) u.charge += (v.charge - u.charge) * t;  // [charge] (a shot in the beat: as in `a` until it is over)
        u.nextFirstBone = v.firstBone + nextBoneOffset;
        u.nextBoneCount = v.boneCount;
        for (int k = 0; k < 2; ++k) u.treads[k] = v.scrollPrev[k] + (v.scroll[k] - v.scrollPrev[k]) * t;
      }
    }
    out->push_back(u);
  }
}

void PadSeats::Apply(Frame* frame) {  // [gateseat] (frame.h)
  if (!on || !frame || !frame->blueprints) return;
  const std::vector<std::string>& names = *frame->blueprints;
  if (names_ != &names || read_ > names.size()) {  // (another game's list)
    names_ = &names;
    read_ = 0;
    kind_.clear();
  }
  kind_.resize(names.size(), 0);
  for (; read_ < names.size(); ++read_) {
    std::string id = names[read_].substr(0, 7);
    for (char& c : id) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    // (uel0301_...: the ready-made upgraded commanders, the same body)
    if (id == "ueb0304" && names[read_].size() == 7) kind_[read_] = 1;
    else if (id == "uel0301" && (names[read_].size() == 7 || names[read_][7] == '_')) kind_[read_] = 2;
  }
  pads_.clear();
  auto kind = [&](const FrameUnit& u) { return u.blueprint < kind_.size() ? kind_[u.blueprint] : uint8_t{0}; };
  for (const FrameUnit& u : frame->units)
    if (kind(u) == 1 && !u.beingBuilt && !u.dead) pads_.push_back({u.position[0], u.position[1], u.position[2]});
  if (pads_.empty()) return;
  for (FrameUnit& u : frame->units) {
    if (kind(u) != 2) continue;
    float near2 = 2.5f * 2.5f;
    for (const auto& p : pads_) {
      const float x = u.position[0] - p[0], z = u.position[2] - p[2];
      if (std::fabs(u.position[1] - p[1]) < 2) near2 = std::min(near2, x * x + z * z);
    }
    const float off = std::clamp((std::sqrt(near2) - 0.25f) / 2.25f, 0.0f, 1.0f);
    const float share = 1 - off * off * (3 - 2 * off);
    if (share <= 0) continue;
    const Vec3 move = Rotate(Quat{u.orientation[0], u.orientation[1], u.orientation[2], u.orientation[3]}, Vec3{0.0459f, 0, 0.2063f}) * share;
    u.position[0] += move.x;
    u.position[2] += move.z;
  }
}

}  // namespace render
