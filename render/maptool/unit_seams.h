// [unitpaint] Hair-thin panel seams and rivets on a unit's flat faces, by a pattern. A groove drawn on a face parts it into panels: each has
// rows of its own, and no seam runs across the groove. The unit's two sides get the same pattern, mirrored. Measures times `unit` as the finish's.
#pragma once
#include <string>
#include <vector>

#include "unit_faces.h"

namespace render {
struct JsonValue;
}

namespace maptool {

// uef, cybran, aeon, seraphim. False: there is none of that name.
bool SeamsPreset(const std::string& name, PanelSeams* seams);
bool ReadSeams(const render::JsonValue& v, PanelSeams* seams, std::string* why);
std::string SeamsJson(const PanelSeams& seams);  // {...}

struct SeamMark {  // what is drawn on a face already: a groove, a bolt, the edge of a field
  FlatPoint a, b;
  float r;
  bool operator==(const SeamMark&) const = default;
};
struct SeamMarks {
  std::vector<SeamMark> bars;
  std::vector<std::vector<FlatPoint>> fields;  // nothing within
  bool operator==(const SeamMarks&) const = default;
};
struct SeamPiece {
  FlatPoint a, b;
  bool rivet;
  bool operator==(const SeamPiece&) const = default;
};
struct FaceSeams {
  SeamMarks marks;
  std::vector<SeamPiece> pieces;
  FlatPoint low{};  // and which of them are near, by cells
  float cell = 1;
  int across = 0, down = 0;
  std::vector<std::vector<uint32_t>> near_;
};
FaceSeams SeamsOn(const PanelSeams& s, const UnitFace& face, float unit, SeamMarks marks);

struct SeamSpot {
  float tint = 1;
  FlatPoint slope{};  // along the face's across and up
};
SeamSpot SeamsAt(const PanelSeams& s, const FaceSeams& face, float x, float y, float texel, float unit);

}  // namespace maptool
