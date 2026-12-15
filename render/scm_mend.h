// [scmmend] A model file (.scm) whose triangles name vertices it does not have, or whose vertices hold values that are no
// numbers, mended before anything reads it. Such files are out there (of 6,757 looked at on 2026-12-14 nine; a mod's warhead
// names vertices past its last in one index of eight, FAF's SRL0310_lod3 has 36 normals that are no numbers), and what they
// hold went to the card as it was: a read past the buffer's end, or a ray tracing tree built from no numbers.
//
// A triangle that names a vertex the file does not have, or one whose place is no number, is made a point (it draws nothing,
// the count stays); such a place, and that of a vertex no triangle is left to use, becomes the first drawn vertex's, so that
// the model's bounds and its bones' boxes hold what is drawn and nothing else (it takes that vertex's bones too); a normal that is no number is made from the triangles round
// it, a tangent or binormal from what the vertex has left, texture coordinates become 0. Everything else stays byte for byte.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "linalg.h"
#include "models.h"

namespace render {

// (a place this far out is no place either: the largest in 6,200 good files here is 798)
inline constexpr float kScmFarthest = 1e5f;

namespace scm_mend {

inline uint32_t Bits(const char* at) {
  uint32_t b;
  std::memcpy(&b, at, sizeof b);
  return b & 0x7fffffffu;
}
// (by the bits, so that no setting of the compiler's can make the question go away)
inline bool Numbers(const char* at, int count, float below = 0) {
  uint32_t limit = 0x7f800000u;  // (from here on: endless, no number)
  if (below > 0) std::memcpy(&limit, &below, sizeof limit);
  bool good = true;
  for (int k = 0; k < count; ++k) good = good && Bits(at + k * 4) < limit;
  return good;
}

}  // namespace scm_mend

// `file`, whose vertices (68 bytes each) and indices lie inside it as the caller has checked; or `mended`, the copy made when
// something had to be. `said`: what, for the log (empty: nothing). `nothing`: no triangle is left to draw.
inline const std::string& MendScm(const std::string& file, int64_t vertexOffset, int64_t vertexCount, int64_t indexOffset, int64_t indexCount,
                                  int indexBytes, std::string* mended, std::string* said, bool* nothing) {
  using scm_mend::Bits;
  using scm_mend::Numbers;
  constexpr int64_t kVertex = static_cast<int64_t>(sizeof(ScmVertex));
  constexpr int kFloats = static_cast<int>(offsetof(ScmVertex, bones) / 4);
  said->clear();
  *nothing = false;
  auto index = [&](const std::string& f, int64_t k) -> int64_t {
    if (indexBytes == 4) {
      uint32_t i;
      std::memcpy(&i, f.data() + indexOffset + k * 4, 4);
      return i;
    }
    uint16_t i;
    std::memcpy(&i, f.data() + indexOffset + k * 2, 2);
    return i;
  };
  int64_t highest = 0;
  for (int64_t k = 0; k < indexCount; ++k) highest = std::max(highest, index(file, k));
  bool good = highest < vertexCount;
  for (int64_t v = 0; v < vertexCount && good; ++v) {
    const char* at = file.data() + vertexOffset + v * kVertex;
    good = Numbers(at, 3, kScmFarthest) && Numbers(at, kFloats);
  }
  if (good) return file;
  // (a file to mend whose header, vertices and indices overlap: mending one would write into the other; refused)
  const int64_t vertexEnd = vertexOffset + vertexCount * kVertex, indexEnd = indexOffset + indexCount * indexBytes;
  if (vertexOffset < 48 || indexOffset < 48 || (vertexOffset < indexEnd && indexOffset < vertexEnd)) {
    *nothing = true;
    *said = "its vertices and indices overlap";
    return file;
  }

  *mended = file;
  std::string& f = *mended;
  auto vertexAt = [&](int64_t v) { return f.data() + vertexOffset + v * kVertex; };
  auto get = [](const char* at) {
    float p[3];
    std::memcpy(p, at, sizeof p);
    return Vec3{p[0], p[1], p[2]};
  };
  auto put = [](char* at, Vec3 v) {
    const float p[3] = {v.x, v.y, v.z};
    std::memcpy(at, p, sizeof p);
  };
  // the places, and the triangles that can be drawn
  std::vector<char> noPlace(static_cast<size_t>(vertexCount), 0);
  int64_t places = 0;
  for (int64_t v = 0; v < vertexCount; ++v) {
    if (!Numbers(vertexAt(v), 3, kScmFarthest)) {
      noPlace[static_cast<size_t>(v)] = 1;
      ++places;
    }
  }
  auto usable = [&](int64_t i) { return i < vertexCount && !noPlace[static_cast<size_t>(i)]; };
  const int64_t triangles = indexCount / 3;
  std::vector<char> drawn(static_cast<size_t>(vertexCount), 0);
  int64_t dropped = 0, first = -1;
  for (int64_t k = 0; k < indexCount; k += 3) {
    const int64_t end = std::min(k + 3, indexCount);  // (a file's last one or two that make no triangle: looked at too)
    bool all = true;
    for (int64_t c = k; c < end; ++c) all = all && usable(index(f, c));
    if (all) {
      for (int64_t c = k; c < end && end == k + 3; ++c) {
        const int64_t i = index(f, c);
        drawn[static_cast<size_t>(i)] = 1;
        if (first < 0) first = i;
      }
      continue;
    }
    std::memset(f.data() + indexOffset + k * indexBytes, 0, static_cast<size_t>((end - k) * indexBytes));
    if (end == k + 3) ++dropped;
  }
  if (first < 0 || dropped >= triangles) {
    *nothing = true;
    return f;
  }
  const Vec3 there = get(vertexAt(first));
  char bonesThere[sizeof(ScmVertex::bones)];
  std::memcpy(bonesThere, vertexAt(first) + offsetof(ScmVertex, bones), sizeof bonesThere);
  for (int64_t v = 0; v < vertexCount; ++v)
    if (noPlace[static_cast<size_t>(v)] || (dropped > 0 && !drawn[static_cast<size_t>(v)])) {
      put(vertexAt(v), there);
      std::memcpy(vertexAt(v) + offsetof(ScmVertex, bones), bonesThere, sizeof bonesThere);  // (its bone's box too)
    }
  // the directions: the normals from the triangles round them, on the side on which the file's own normals lie
  constexpr size_t kNormal = offsetof(ScmVertex, normal), kTangent = offsetof(ScmVertex, tangent), kBinormal = offsetof(ScmVertex, binormal);
  std::vector<char> noNormal(static_cast<size_t>(vertexCount), 0);
  int64_t normals = 0, frames = 0, paints = 0;
  for (int64_t v = 0; v < vertexCount; ++v)
    if (!Numbers(vertexAt(v) + kNormal, 3)) noNormal[static_cast<size_t>(v)] = 1, ++normals;
  if (normals > 0) {
    std::vector<Vec3> sums(static_cast<size_t>(vertexCount));
    double side = 0;
    for (int64_t t = 0; t < triangles; ++t) {
      const int64_t i[3] = {index(f, t * 3), index(f, t * 3 + 1), index(f, t * 3 + 2)};
      const Vec3 a = get(vertexAt(i[0])), b = get(vertexAt(i[1])), c = get(vertexAt(i[2]));
      const Vec3 face = Cross(b - a, c - a);  // (as long as the triangle is large)
      for (int64_t v : i) {
        if (noNormal[static_cast<size_t>(v)]) {
          sums[static_cast<size_t>(v)] = sums[static_cast<size_t>(v)] + face;
        } else {
          const double turned = static_cast<double>(Dot(face, get(vertexAt(v) + kNormal)));
          if (std::isfinite(turned)) side += turned;
        }
      }
    }
    for (int64_t v = 0; v < vertexCount; ++v) {
      if (!noNormal[static_cast<size_t>(v)]) continue;
      const Vec3 sum = sums[static_cast<size_t>(v)];
      const float length = Length(sum);
      put(vertexAt(v) + kNormal, length > 1e-12f && length < 1e18f ? sum * ((side < 0 ? -1.0f : 1.0f) / length) : Vec3{0, 1, 0});
    }
  }
  // the hand of the file's own frames (most have binormal = tangent x normal; mirrored texture coordinates the other)
  double hand = 0;
  for (int64_t v = 0; v < vertexCount; ++v) {
    const char* at = vertexAt(v);
    if (Numbers(at + kNormal, 3) && Numbers(at + kTangent, 3) && Numbers(at + kBinormal, 3)) {
      const double h = static_cast<double>(Dot(Cross(get(at + kTangent), get(at + kNormal)), get(at + kBinormal)));
      if (std::isfinite(h)) hand += h;
    }
  }
  const float sign = hand < 0 ? -1.0f : 1.0f;
  for (int64_t v = 0; v < vertexCount; ++v) {
    char* at = vertexAt(v);
    const bool tangent = Numbers(at + kTangent, 3), binormal = Numbers(at + kBinormal, 3);
    if (!tangent || !binormal) {
      ++frames;
      const Vec3 n = get(at + kNormal);
      Vec3 made = tangent ? Cross(get(at + kTangent), n) * sign : binormal ? Cross(n, get(at + kBinormal)) * sign : Vec3{0, 0, 0};
      const float length = Length(made);
      if (length > 1e-6f && length < 1e6f) {
        put(at + (tangent ? kBinormal : kTangent), made * (1 / length));
      } else {  // (nothing to go by: any two across the normal)
        Vec3 along = Cross(std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, n);
        const float l = Length(along);
        along = l > 1e-6f && l < 1e6f ? along * (1 / l) : Vec3{1, 0, 0};
        const Vec3 across = Cross(along, n) * sign;
        if (!tangent) put(at + kTangent, along);  // (the one that is a number kept)
        if (!binormal) put(at + kBinormal, Numbers(reinterpret_cast<const char*>(&across), 3) ? across : Vec3{0, 0, 1});
      }
    }
    bool paint = true;
    for (int k = static_cast<int>(offsetof(ScmVertex, uv0) / 4); k < kFloats; ++k)
      if (!Numbers(at + k * 4, 1)) std::memset(at + k * 4, 0, 4), paint = false;
    if (!paint) ++paints;
  }
  auto add = [&](int64_t count, int64_t of, const char* what) {
    if (count > 0) *said += (said->empty() ? "" : "; ") + std::to_string(count) + " of " + std::to_string(of) + " " + what;
  };
  add(dropped, triangles, "triangles left out (a vertex that is not there, or without a place)");
  add(places, vertexCount, "places were no numbers");
  add(normals, vertexCount, "normals were no numbers");
  add(frames, vertexCount, "tangents or binormals were no numbers");
  add(paints, vertexCount, "texture coordinates were no numbers");
  if (said->empty()) *said = "an index past its last vertex, in no triangle";
  return f;
}

}  // namespace render
