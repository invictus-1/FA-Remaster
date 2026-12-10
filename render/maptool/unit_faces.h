// [unitparts] The flat faces of a unit at rest: each with its outline, and which are alike. World units (model units times `scale`).
#pragma once
#include <array>
#include <vector>

#include "../models.h"
#include "unit_paint.h"

namespace maptool {

using FlatPoint = std::array<float, 2>;

struct FaceEdge {  // a piece of a face's rim where the surface really ends or turns
  FlatPoint a, b;
  bool out;  // it stands out (no: another surface rises there)
};

struct UnitFace {
  int bone = 0;
  render::Vec3 middle, normal, across, up;  // (SurfaceAxes' own; its middle is its outline's box's)
  std::vector<FlatPoint> outline;           // anticlockwise seen from outside, about its middle
  float area = 0, wide = 0, high = 0;
  bool holes = false;
  std::vector<std::pair<FlatPoint, FlatPoint>> rims;  // all of its rim, holes too
  std::vector<FaceEdge> edges;                         // (FindEdges)
  render::Vec3 Place(FlatPoint p) const { return middle + across * p[0] + up * p[1]; }
};

class UnitFaces {
 public:
  // `bend`: what turns no more than so many degrees from a face's largest triangle is one with it, its outline as seen along that triangle's
  // normal (0: only what lies in its plane).
  UnitFaces(const render::UnitSurface& surface, float scale, float extent, float bend = 0);
  const std::vector<UnitFace>& All() const { return faces_; }
  int Nearest(const render::UnitSurface& surface, const PaintPoint& point) const;  // the one whose triangle is nearest to this place (-1: none there)
  int Of(uint32_t triangle) const { return of_[triangle]; }  // of UnitSurface::corners; -1: none
  void FindEdges(const render::UnitSurface& surface);
  int At(const PaintPoint& point) const;       // the one this place (model units) is on; -1: none, or it is no flat one
  PaintPoint Moved(const PaintPoint& point, int from, int to) const;  // the same place on a face like it, turned over where that fits better
  std::vector<int> Alike(int face) const;      // of its size and shape, as high up and as steep; itself the first

 private:
  std::vector<UnitFace> faces_;
  std::vector<int> of_;
  float scale_, extent_;
};

// An outline drawn in by as much as `most` without an edge of it turning over (some of its corners may go for that). Empty: it is too narrow.
std::vector<FlatPoint> RoomFor(std::vector<FlatPoint> outline, float most);
std::vector<FlatPoint> DrawnIn(const std::vector<FlatPoint>& outline, float by);
// What is left of it where x * a + y * b <= c.
std::vector<FlatPoint> CutOff(const std::vector<FlatPoint>& outline, float a, float b, float c);
float AreaOf(const std::vector<FlatPoint>& outline);

}  // namespace maptool
