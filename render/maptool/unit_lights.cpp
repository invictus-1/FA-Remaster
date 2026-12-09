// [smalllights] Rows of windows and small lights laid on a unit (part_lights.h has their shapes).
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

#include "unit_parts.h"

namespace maptool {

using render::Vec3;

namespace {

constexpr float kDegree = 3.14159265f / 180;
Vec3 Mirrored(Vec3 v) { return {-v.x, v.y, v.z}; }

int LightRole(const Kit& kit) {
  for (size_t i = 0; i < kit.roles.size(); ++i)
    if (kit.roles[i].glow > 0) return static_cast<int>(i);
  return -1;
}

bool TonesOf(const Kit& kit, const KitPiece& piece, const LightShape& s, const std::vector<int>& roles, std::vector<KitRole>* palette, LightTones* tones, std::string* why) {
  const int light = LightRole(kit);
  if (light < 0) return *why = "the kit " + kit.name + " has no tone that shines", false;
  tones->own = roles[static_cast<size_t>(piece.role)];
  if ((tones->inside = s.inside.empty() ? roles[static_cast<size_t>(DarkOf(kit))] : ToneOf(kit, s.inside, piece.role, roles, palette, why)) < 0) return false;
  auto put = [&](const KitRole& r) {
    if (const auto at = std::find(palette->begin(), palette->end(), r); at != palette->end()) return static_cast<int>(at - palette->begin());
    palette->push_back(r);
    return static_cast<int>(palette->size()) - 1;
  };
  KitRole glass;
  glass.name = "glass", glass.color[0] = 0.03f, glass.color[1] = 0.04f, glass.color[2] = 0.05f, glass.roughness = 0.12f, glass.metal = 0.2f;
  tones->glass = put(glass);
  const KitRole full = (*palette)[static_cast<size_t>(roles[static_cast<size_t>(light)])];
  for (size_t i = 0; i < 4; ++i) {
    KitRole r = full;
    if (i && s.vary > 0) r.glow *= 1 - s.vary * 0.28f * static_cast<float>(i), r.name += " " + std::to_string(std::lround(r.glow * 100)) + "%";
    tones->lit[i] = put(r);
  }
  return true;
}

}  // namespace

bool PartMaker::AddLightRows(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, bool flip, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const {
  const LightShape& s = part.light.height >= 0 ? part.light : piece.light;
  LightTones tones;
  if (!TonesOf(kit, piece, s, roles, palette, &tones, why)) return false;
  const float h = s.height > 0 ? s.height * part.size : std::clamp(extent_ * 0.006f, 0.018f, 0.09f) * s.scale * part.size;
  const int rows = static_cast<int>(s.rows);
  const bool strip = s.pane == "strip", shared = strip || s.frame == "shared";
  const float tall = FrameHeight(s, h, shared ? rows : 1), end = FrameEnd(s, h, shared ? rows : 1), wide = h * s.width, thick = h * std::max(s.raise, 0.05f);
  // a bone of its own for what shines by itself, the same for both sides where they ride on the same one
  auto groups = [&](int bone) {
    std::vector<int> out;
    if (s.play == "steady") return out;
    const int count = LightGroups(s);
    for (size_t i = 0; i + static_cast<size_t>(count) <= made->wheels.size(); i += static_cast<size_t>(count))
      if (made->wheels[i].bone == bone)
        for (int k = 0; k < count; ++k) out.push_back(MadePart::kWheel + static_cast<int>(i) + k);
    for (int k = 0; k < count && static_cast<int>(out.size()) < count; ++k) {
      MadePart::Wheel w;
      w.bone = bone, w.at = model_->bones[static_cast<size_t>(bone)].position, w.way = 0, w.period = s.period, w.low = s.low, w.beat = s.play != "pulse";
      // (a higher phase shines earlier)
      const float along = static_cast<float>(k) / static_cast<float>(count);
      w.phase = s.runs == "reverse" ? along : along > 0 ? 1 - along : 0;
      out.push_back(MadePart::kWheel + static_cast<int>(made->wheels.size())), made->wheels.push_back(w);
    }
    return out;
  };
  std::vector<std::vector<PaintPoint>> runs;
  for (const PaintPoint& p : points) {
    if (runs.empty() || p.starts) runs.emplace_back();
    runs.back().push_back(p);
  }
  for (const std::vector<PaintPoint>& run : runs) {
    float length = 0;
    for (size_t i = 1; i < run.size(); ++i) length += Length(run[i].at - run[i - 1].at) * scale_;
    auto on = [&](float far) {
      far = std::clamp(far, 0.0f, length);
      PaintPoint p = run[0];
      for (size_t i = 1; i < run.size(); ++i) {
        const float step = Length(run[i].at - run[i - 1].at) * scale_, t = std::clamp(far / std::max(step, 1e-9f), 0.0f, 1.0f);
        const Vec3 n = Lerp(run[i - 1].normal, run[i].normal, t);
        p = t < 0.5f ? run[i - 1] : run[i];
        p.at = Lerp(run[i - 1].at, run[i].at, t), p.normal = Length(n) < 0.1f ? p.normal : Normalize(n);
        if (far <= step) break;
        far -= step;
      }
      return p;
    };
    const bool line = run.size() > 1 && length > h * 0.5f;
    // how many side by side, and how far apart
    int columns = static_cast<int>(s.columns);
    if (strip) columns = s.play == "run" || s.play == "alternate" ? static_cast<int>(std::max(s.columns, s.steps)) : std::max(columns, 1);
    else if (!columns) columns = line ? std::clamp(static_cast<int>((length - 2 * end + h * s.gap) / (wide + h * s.gap) + 0.02f), 1, 200) : static_cast<int>(s.alone);
    const float own = strip ? wide + 2 * end : 2 * end + static_cast<float>(columns) * wide + static_cast<float>(columns - 1) * h * s.gap;
    const float least = strip ? h : 2 * end + static_cast<float>(columns) * wide + static_cast<float>(columns - 1) * h * 0.05f, all = !line ? own : strip || columns > 1 ? std::max(length, least) : own;
    if (columns * rows > 4000) return *why = "that would be " + std::to_string(columns * rows) + " panes: fewer or larger ones", false;
    auto clear = [&](Frame f, float w, float high) {  // (what stands out of the hull there stays under the panes)
      const float pane = h * (s.raise - (s.frame == "none" ? 0 : std::min(s.depth, s.raise * 0.8f)) - 0.02f);
      const int across = std::clamp(static_cast<int>(w / h), 4, 60);
      float out = 0;
      for (int k = 0; k < (across + 1) * 5; ++k) {
        const float y = (static_cast<float>(k % 5) / 4 - 0.5f) * high * 0.8f, x = (static_cast<float>(k / 5) / static_cast<float>(across) - 0.5f) * w * 0.98f + y * s.slant;
        float height = 0;
        if (const float over = f.Over(x, y), look = pane + h * 1.2f; Under(f, x, y, over + look, look, &height)) out = std::max(out, height - over - pane);
      }
      f.bend[0] += out;
      return f;
    };
    auto seat = [&](const PaintPoint& p, Vec3 along, float w, float high) {
      const Vec3 normal = flip ? Mirrored(p.normal) : p.normal;
      if (flip) along = Mirrored(along);
      Vec3 across, up;
      SurfaceAxes(normal, Length(along) > 1e-6f ? 0 : part.turn, &across, &up);
      if (Length(along) > 1e-6f) {
        Vec3 a = along - normal * Dot(along, normal);
        a = Length(a) < 1e-6f ? across : Normalize(a);
        if (Dot(a, across) < -0.05f) a = a * -1.0f;
        const Vec3 u = Cross(normal, a);
        const float c = std::cos(part.turn * kDegree), n = std::sin(part.turn * kDegree);
        across = a * c - u * n, up = u * c + a * n;
      }
      if (flip) across = Mirrored(across), up = Mirrored(up);
      return clear(Seat(p, across, up, w, high, thick, true), w, high);
    };
    auto add = [&](const Frame& f, Vec3 along, int bone, float w, int count, int first, int row, int high) {
      LightField field;
      field.height = h, field.length = w, field.columns = count, field.first = first, field.all = columns, field.row = row, field.rows = high, field.bone = bone, field.flip = flip, field.backward = Dot(f.across, along) < 0;
      field.groups = groups(bone);
      field.place = [&](float x, float y, float z) { return f.Place(x, y, part.lift + z); };
      field.foot = [&](float x, float y) {
        const float over = f.Over(x, y) + part.lift, look = thick * 2 + std::min(w, tall) * 0.5f;
        float height = 0;
        return (Under(f, x, y, over + thick, thick + look + part.lift, &height) ? std::min(height - over, 0.0f) : -thick * 0.5f) - thick * 0.08f;
      };
      field.bent = [&](float a, float b) { return std::fabs(f.Over((a + b) * 0.5f, 0) - (f.Over(a, 0) + f.Over(b, 0)) * 0.5f) > h * 0.04f; };
      std::vector<std::array<float, 2>> outline;
      AddLights(s, tones, field, level, raw, &outline);
      made->lines.emplace_back();
      for (size_t i = 0; i <= outline.size(); ++i) made->lines.back().push_back({bone, f.Place(outline[i % outline.size()][0], outline[i % outline.size()][1], part.lift + thick) * (1 / scale_), f.out, i == 0});
      ++made->pieces, ++raw->now, made->like.push_back(flip);
    };
    const float middle = length * 0.5f;
    auto way = [&](float at, float by) {  // the line's there
      const Vec3 along = line ? on(at + by).at - on(at - by).at : Vec3{};
      return line && Length(along) * scale_ < h * 0.01f ? run.back().at - run[0].at : along;
    };
    if (!shared && level < 2) {  // each on its own place of the hull
      const float each = wide + 2 * end, step = columns > 1 ? (all - each) / static_cast<float>(columns - 1) : 0;
      const PaintPoint p0 = on(middle);
      const Frame whole = line ? Frame() : seat(p0, {}, all, FrameHeight(s, h, rows));
      for (int i = 0; i < columns; ++i) {
        const float x = (static_cast<float>(i) - static_cast<float>(columns - 1) * 0.5f) * step;
        const PaintPoint p = line ? on(middle + x) : p0;
        const Frame f = line ? seat(p, way(middle + x, std::max(each, length * 0.08f)), each, tall) : whole;
        for (int j = 0; j < rows; ++j) {
          const float y = (static_cast<float>(j) - static_cast<float>(rows - 1) * 0.5f) * std::max(h * (1 + s.rowGap), tall * 1.02f), over = (line ? 0 : x) + y * s.slant;
          Frame one = f;
          if (over != 0 || y != 0) {
            PaintPoint q = p;
            q.at = f.Place(over, y, 0) * (1 / scale_), q.normal = f.Normal(over, y);
            const Vec3 up = Normalize(f.up - q.normal * Dot(f.up, q.normal));
            one = clear(Seat(q, Cross(up, q.normal) * (Dot(Cross(f.across, f.up), f.out) < 0 ? -1.0f : 1.0f), up, each, tall, thick, true), each, tall);
          }
          add(one, Vec3{}, p.bone, each, 1, i, j, 1);
        }
      }
      continue;
    }
    // one frame, or several where the hull turns or steps away under the line
    struct Laid {
      PaintPoint p;
      Frame f;
      Vec3 along;
    };
    std::vector<Laid> best;
    float nearest = 1e9f;
    const int most = level >= 2 && !shared ? 1 : line ? (strip ? 12 : std::clamp(static_cast<int>(all / (2 * end + wide + h * 0.12f)), 1, std::min(columns, 12))) : 1;
    for (int frames : {1, 2, 3, 4, 6, 8, 12}) {
      if (frames > most) break;
      std::vector<Laid> laid;
      float worst = 0;
      const float w = all / static_cast<float>(frames);
      for (int k = 0; k < frames; ++k) {
        const float at = middle + (static_cast<float>(k) - static_cast<float>(frames - 1) * 0.5f) * w;
        Laid l{on(at), {}, way(at, w * 0.45f)};
        l.f = seat(l.p, l.along, w, FrameHeight(s, h, rows));
        for (int i = -4; i <= 4 && line; ++i) {
          const Vec3 to = on(at + w * 0.12f * static_cast<float>(i)).at * scale_ - l.f.at;
          const float x = Dot(to, l.f.across), y = Dot(to, l.f.up);
          worst = std::max({worst, std::fabs(Dot(to, l.f.out) - l.f.Over(x, y)), std::fabs(y) - h * 0.5f});
        }
        if (k) {  // (and how far its end is from the last one's: a row over a ledge stays one)
          const Laid& b = laid.back();
          const float x0 = Dot(b.f.across, b.along) < 0 ? -w * 0.5f : w * 0.5f, x1 = Dot(l.f.across, l.along) < 0 ? w * 0.5f : -w * 0.5f;
          worst = std::max(worst, Length(b.f.Place(x0, 0, 0) - l.f.Place(x1, 0, 0)) * 1.5f);
        }
        laid.push_back(l);
      }
      if (worst < nearest * 0.7f) nearest = worst, best = std::move(laid);
      if (nearest < h * 0.6f + thick) break;
    }
    if (line && nearest > h * 1.5f + thick) made->notes.push_back("the hull steps under the line: it does not lie on it everywhere");
    const int frames = static_cast<int>(best.size());
    if (!strip && !s.columns && frames > 1)  // (as many as fit in each, none squeezed)
      columns = frames * std::max(static_cast<int>((all / static_cast<float>(frames) - h * 0.12f - 2 * end + h * s.gap) / (wide + h * s.gap) + 0.02f), 1);
    int first = 0;
    for (int k = 0; k < frames; ++k) {
      const Laid& l = best[static_cast<size_t>(k)];
      const int count = strip ? std::max((columns * (k + 1)) / frames - first, 1) : (columns * (k + 1)) / frames - first;
      const float w = all / static_cast<float>(frames);
      add(l.f, l.along, l.p.bone, frames > 1 ? w - h * 0.12f : w, count, first, 0, rows);
      first += count;
    }
  }
  return true;
}

void LightPicture(const Kit& kit, const KitPiece& piece, std::vector<KitRole>* palette, RawPart* raw) {
  std::vector<int> roles(kit.roles.size());
  std::iota(roles.begin(), roles.end(), 0);
  LightShape s = piece.light;
  LightTones tones;
  std::string why;
  if (!TonesOf(kit, piece, s, roles, palette, &tones, &why)) return;
  const bool strip = s.pane == "strip", each = !strip && s.frame != "shared";
  const int columns = strip ? 1 : static_cast<int>(std::min(s.alone, 6.0f)), rows = static_cast<int>(s.rows);
  const float high = FrameHeight(s, 1, each ? 1 : rows), end = FrameEnd(s, 1, each ? 1 : rows), wide = strip ? std::min(s.width, 10.0f) : s.width;
  for (int k = 0; k < (each ? columns * rows : 1); ++k) {
    const float x = each ? (static_cast<float>(k % columns) - static_cast<float>(columns - 1) * 0.5f) * std::max(wide + std::min(s.gap, 1.5f), wide + 2 * end) : 0, y = each ? (static_cast<float>(k / columns) - static_cast<float>(rows - 1) * 0.5f) * high * 1.1f : 0;
    LightField f;
    f.length = each || strip ? wide + 2 * end : 2 * end + static_cast<float>(columns) * wide + static_cast<float>(columns - 1) * s.gap;
    f.columns = each ? 1 : columns, f.first = each ? k % columns : 0, f.all = columns, f.row = each ? k / columns : 0, f.rows = each ? 1 : rows;
    f.place = [x, y](float px, float py, float z) { return Vec3{x + px, y + py, z}; };
    f.foot = [](float, float) { return 0.0f; };
    AddLights(s, tones, f, 0, raw, nullptr);
  }
}

}  // namespace maptool
