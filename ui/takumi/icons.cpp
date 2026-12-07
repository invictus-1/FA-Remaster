// (icons.h)
#include "icons.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace takumi {
namespace {

constexpr float kPi = 3.14159265f;

struct Pen {
  ImDrawList* list;
  ImVec2 at;
  float scale, width;
  ImU32 colour;
  ImVector<ImVec2> line;
  void To(float x, float y) { line.push_back({at.x + x * scale, at.y + y * scale}); }
  void End(bool closed) {
    if (line.Size > 1) {
      list->AddPolyline(line.Data, line.Size, colour, width, closed ? ImDrawFlags_Closed : ImDrawFlags_None);
      if (!closed)  // (the ends round: the list's lines end square)
        for (const ImVec2& p : {line.front(), line.back()}) list->AddCircleFilled(p, width * 0.5f, colour, 10);
    }
    line.clear();
  }
};

float Number(const char** s) {
  while (**s == ' ' || **s == ',') ++*s;
  // (by hand: "1.6-1" and ".6.5" are two numbers each, which strtof reads right, but not "0 1 08" of an arc's flags)
  char* end = nullptr;
  const float v = std::strtof(*s, &end);
  *s = end;
  return v;
}
bool More(const char* s) {
  while (*s == ' ' || *s == ',') ++s;
  return *s && (std::isdigit(static_cast<unsigned char>(*s)) || *s == '-' || *s == '.');
}

// an elliptical arc of a circle's kind (rx = ry, no turn: all the icons have)
void Arc(Pen& pen, float x0, float y0, float r, bool large, bool sweep, float x1, float y1) {
  const float dx = (x0 - x1) / 2, dy = (y0 - y1) / 2, d2 = dx * dx + dy * dy;
  if (d2 <= 0) return;
  r = std::fmax(r, std::sqrt(d2));
  const float k = (large == sweep ? -1.0f : 1.0f) * std::sqrt(std::fmax(0.0f, (r * r - d2) / d2));
  const float cx = k * dy + (x0 + x1) / 2, cy = -k * dx + (y0 + y1) / 2;
  const float a0 = std::atan2(y0 - cy, x0 - cx);
  float turn = std::atan2(y1 - cy, x1 - cx) - a0;
  if (sweep && turn < 0) turn += 2 * kPi;
  if (!sweep && turn > 0) turn -= 2 * kPi;
  for (int i = 1; i <= 16; ++i) pen.To(cx + r * std::cos(a0 + turn * static_cast<float>(i) / 16), cy + r * std::sin(a0 + turn * static_cast<float>(i) / 16));
}

}  // namespace

void DrawPath(ImDrawList* list, const char* s, ImVec2 at, float scale, ImU32 colour, float width) {
  Pen pen{list, at, scale, width * scale, colour, {}};
  float x = 0, y = 0, startX = 0, startY = 0, cx = 0, cy = 0;  // (cx, cy: the last curve's second handle, for S)
  char command = 'M';
  while (*s) {
    while (*s == ' ' || *s == ',') ++s;
    if (!*s) break;
    if (std::isalpha(static_cast<unsigned char>(*s))) command = *s++;
    else if (!More(s)) break;  // (not a path)
    const bool by = std::islower(static_cast<unsigned char>(command)) != 0;
    const float ox = by ? x : 0, oy = by ? y : 0;
    const char kind = static_cast<char>(std::toupper(static_cast<unsigned char>(command)));
    switch (kind) {
      case 'M':
        pen.End(false);
        x = startX = ox + Number(&s), y = startY = oy + Number(&s);
        pen.To(x, y);
        command = by ? 'l' : 'L';
        break;
      case 'L': x = ox + Number(&s), y = oy + Number(&s), pen.To(x, y); break;
      case 'H': x = ox + Number(&s), pen.To(x, y); break;
      case 'V': y = oy + Number(&s), pen.To(x, y); break;
      case 'C':
      case 'S': {
        const float x0 = x, y0 = y;
        float ax = 2 * x - cx, ay = 2 * y - cy;
        if (kind == 'C') ax = ox + Number(&s), ay = oy + Number(&s);
        cx = ox + Number(&s), cy = oy + Number(&s);
        x = ox + Number(&s), y = oy + Number(&s);
        for (int i = 1; i <= 14; ++i) {
          const float t = static_cast<float>(i) / 14, u = 1 - t;
          pen.To(u * u * u * x0 + 3 * u * u * t * ax + 3 * u * t * t * cx + t * t * t * x, u * u * u * y0 + 3 * u * u * t * ay + 3 * u * t * t * cy + t * t * t * y);
        }
        break;
      }
      case 'A': {
        const float r = Number(&s);
        Number(&s), Number(&s);
        const bool large = Number(&s) != 0, sweep = Number(&s) != 0;
        const float x0 = x, y0 = y;
        x = ox + Number(&s), y = oy + Number(&s);
        Arc(pen, x0, y0, r, large, sweep, x, y);
        break;
      }
      case 'Z':
        if (pen.line.Size > 2 && std::hypot(pen.line.back().x - pen.line.front().x, pen.line.back().y - pen.line.front().y) < 0.01f * pen.scale) pen.line.pop_back();
        pen.End(true);
        x = startX, y = startY;
        break;
      default: return;
    }
    if (kind != 'C' && kind != 'S') cx = x, cy = y;
  }
  pen.End(false);
}

}  // namespace takumi
