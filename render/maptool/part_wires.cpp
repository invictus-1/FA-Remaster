// [unitparts] The wires (unit_parts.h). One whose ends are on one bone is laid round what is in its way, once. One between two bones has
// the same curve here as in the game (wire_curve.h), where its links move with its ends. And the check of both as the turrets turn.
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "../machinery.h"
#include "unit_parts.h"

namespace maptool {

using render::Vec3;

static Vec3 Least(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
static Vec3 Most(Vec3 a, Vec3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

static float LongOf(const std::vector<Vec3>& line) {
  float all = 0;
  for (size_t i = 1; i < line.size(); ++i) all += Length(line[i] - line[i - 1]);
  return all;
}

// A line at equal steps.
static std::vector<Vec3> Evenly(const std::vector<Vec3>& line, size_t count) {
  const float all = LongOf(line);
  std::vector<Vec3> out;
  size_t k = 1;
  float before = 0;
  for (size_t i = 0; i < count; ++i) {
    const float at = all * static_cast<float>(i) / static_cast<float>(count - 1);
    while (k + 1 < line.size() && before + Length(line[k] - line[k - 1]) < at) before += Length(line[k] - line[k - 1]), ++k;
    out.push_back(Lerp(line[k - 1], line[k], std::clamp((at - before) / std::max(Length(line[k] - line[k - 1]), 1e-9f), 0.0f, 1.0f)));
  }
  return out;
}

// A bone's place and turn as the unit is posed, model units.
static void BoneNow(const render::Model& model, const std::vector<render::FrameBone>& pose, int bone, Vec3* at, render::Quat* turn) {
  const size_t b = static_cast<size_t>(std::clamp(bone, 0, static_cast<int>(model.bones.size()) - 1));
  *at = model.bones[b].position, *turn = model.bones[b].rotation;
  if (b >= pose.size()) return;
  *at = Vec3{pose[b].position[0], pose[b].position[1], pose[b].position[2]} * (1 / std::max(model.scale, 1e-6f));
  *turn = {pose[b].orientation[0], pose[b].orientation[1], pose[b].orientation[2], pose[b].orientation[3]};
}

// A turret through all it can, its barrel too: 9 to 17 ways round, 5 up and down.
static std::vector<BoneTurns> TurnsOf(const Turret& t) {
  std::vector<BoneTurns> out;
  const int across = t.yaw.empty() || t.yawFrom == t.yawTo ? 1 : t.yawTo - t.yawFrom > 200 ? 17 : 9, down = t.pitch.empty() || t.pitchFrom == t.pitchTo ? 1 : 5;
  for (int y = 0; y < across; ++y)
    for (int p = 0; p < down; ++p) {
      BoneTurns turns;
      if (across > 1) turns[t.yaw].first = t.yawFrom + (t.yawTo - t.yawFrom) * static_cast<float>(y) / static_cast<float>(across - 1);
      if (down > 1) turns[t.pitch].second = t.pitchFrom + (t.pitchTo - t.pitchFrom) * static_cast<float>(p) / static_cast<float>(down - 1);
      if (!turns.empty()) out.push_back(std::move(turns));
    }
  return out;
}

std::shared_ptr<const PartSpace> PartMaker::SpaceIn(Vec3 low, Vec3 high, float cell) const {
  const auto every = [](int) { return true; };
  if (!whole_) {
    const float size = extent_ / 110;
    const Vec3 room{size * 3, size * 3, size * 3};
    Vec3 from{1e30f, 1e30f, 1e30f}, to = from * -1.0f;
    for (Vec3 p : surface_->points) from = Least(from, p * scale_), to = Most(to, p * scale_);
    whole_ = std::make_shared<PartSpace>(*surface_, scale_, from - room, to + room, size, nullptr, every);
  }
  // (an end dragged a little: the same box)
  if (last_ && last_->CellSize() <= cell * 1.3f && last_->CellSize() >= cell * 0.6f && last_->Holds(low, high)) return last_;
  const Vec3 room = (high - low) * 0.1f + Vec3{cell, cell, cell} * 2.0f;
  return last_ = std::make_shared<PartSpace>(*surface_, scale_, low - room, high + room, cell, whole_.get(), every);
}

std::vector<Vec3> PartMaker::FixedWire(const render::WireEnds& ends, const std::vector<PaintPoint>& points, const UnitPart& part, float thick, float stiff, float sag, MadePart* made) const {
  const float lead = thick * 2.2f;  // (straight out of its sockets so far)
  std::vector<Vec3> stops = {ends.a + ends.wayA * lead};
  for (size_t i = 1; i + 1 < points.size(); ++i) stops.push_back(points[i].at * scale_ + points[i].normal * (thick * 1.1f + part.lift));
  stops.push_back(ends.b + ends.wayB * lead);
  Vec3 low = stops[0], high = low;
  for (Vec3 p : stops) low = Least(low, p), high = Most(high, p);
  const float round = std::max(Length(high - low) * 0.3f, thick * 8);
  low = low - Vec3{round, round, round}, high = high + Vec3{round, round, round};
  const Vec3 box = high - low;
  const auto space = SpaceIn(low, high, std::max(std::max({box.x, box.y, box.z}) / 110, thick * 0.6f));
  std::vector<Vec3> way = {ends.a, stops[0]};
  std::vector<float> pins;  // (how far along each place it passes over is)
  float gone = lead;
  for (size_t i = 1; i < stops.size(); ++i) {
    std::vector<Vec3> next = space->Way(stops[i - 1], stops[i], thick);
    if (next.empty()) {
      next = {stops[i]};
      made->notes.push_back("no free way was found between two of its places: it goes straight there");
    }
    for (Vec3 p : next) gone += Length(p - way.back()), way.push_back(p);
    if (i + 1 < stops.size()) pins.push_back(gone);
  }
  way.push_back(ends.b);
  const float whole = LongOf(way);
  const size_t n = static_cast<size_t>(std::clamp(whole / (thick * 0.9f), 24.0f, 260.0f));
  std::vector<Vec3> line = Evenly(way, n);
  std::vector<uint8_t> held(n, 0);
  for (size_t i = 0; i < pins.size(); ++i) {
    const size_t at = std::clamp<size_t>(static_cast<size_t>(std::lround(pins[i] / whole * static_cast<float>(n - 1))), 1, n - 2);
    held[at] = 1, line[at] = stops[i + 1];
  }
  for (size_t i = 0; i < n; ++i) {
    const float from = whole * static_cast<float>(i) / static_cast<float>(n - 1), to = whole - from;
    if (from <= lead * 0.8f) line[i] = ends.a + ends.wayA * from, held[i] = 2;
    if (to <= lead * 0.8f) line[i] = ends.b + ends.wayB * to, held[i] = 2;
  }
  auto push = [&](Vec3& p, float room) {
    const float away = space->Away(p);
    if (away < room) p += space->Out(p) * std::min(room - away, thick * 0.5f);
  };
  const float room = thick * 1.02f;
  std::vector<Vec3> now = line;
  for (int k = 0; k < 400; ++k) {  // pulled tight round what is in its way
    for (size_t i = 1; i + 1 < n; ++i)
      if (!held[i]) now[i] = (line[i - 1] + line[i + 1]) * 0.45f + line[i] * 0.1f, push(now[i], room);
    line = now;
  }
  // then its slack: down where it hangs, else away from the unit
  const float step = LongOf(line) * (1 + made->slack) / static_cast<float>(n - 1);
  Vec3 out;
  for (const PaintPoint& p : points) out += p.normal;
  out = Length(out) < 0.1f ? Vec3{0, 1, 0} : Normalize(out);
  const Vec3 pull = Vec3{0, -1, 0} * (sag * step * 0.12f) + out * ((1 - sag) * step * 0.03f);
  for (int k = 0; k < 300; ++k) {
    now = line;
    for (size_t i = 1; i + 1 < n; ++i)
      if (!held[i]) now[i] = line[i] + ((line[i - 1] + line[i + 1]) * 0.5f - line[i]) * (0.25f + 0.5f * stiff) + pull;
    for (int again = 0; again < 4; ++again)
      for (size_t i = 0; i + 1 < n; ++i) {
        if (held[i] && held[i + 1]) continue;
        const Vec3 between = now[i + 1] - now[i];
        const float off = 1 - step / std::max(Length(between), 1e-9f);
        if (!held[i]) now[i] += between * (held[i + 1] ? off : off * 0.5f);
        if (!held[i + 1]) now[i + 1] -= between * (held[i] ? off : off * 0.5f);
      }
    for (size_t i = 1; i + 1 < n; ++i)
      if (!held[i]) push(now[i], room);
    line = now;
  }
  // no kink where it lies over an edge: rounder the stiffer it is
  for (int k = 0; k < 4 + static_cast<int>(stiff * 24); ++k) {
    now = line;
    for (size_t i = 1; i + 1 < n; ++i) {
      if (held[i] == 2) continue;
      line[i] = now[i] * 0.5f + (now[i - 1] + now[i + 1]) * 0.25f;
      if (k % 2 == 0) push(line[i], thick * 0.9f);
    }
  }
  float deep = 0;
  for (size_t i = 0; i < n; ++i)
    if (held[i] != 2) deep = std::min(deep, space->Away(line[i]));
  if (deep < -thick) made->notes.push_back("it goes into the unit somewhere: give it a place to pass over there");
  return line;
}

// At each place of a wire the way off the hull, square to the wire and without a sudden turn.
std::vector<Vec3> PartMaker::Outward(const std::vector<Vec3>& line, const std::vector<Vec3>& ways, const render::WireEnds& ends, float thick, bool rough) const {
  const size_t n = line.size();
  std::vector<Vec3> out(n);
  std::shared_ptr<const PartSpace> space;
  if (!rough) {
    Vec3 low = line[0], high = low;
    for (Vec3 p : line) low = Least(low, p), high = Most(high, p);
    const float round = std::max(Length(high - low) * 0.1f, thick * 6);
    low = low - Vec3{round, round, round}, high = high + Vec3{round, round, round};
    const Vec3 box = high - low;
    space = last_ && last_->Holds(low, high) ? last_ : SpaceIn(low, high, std::max(std::max({box.x, box.y, box.z}) / 110, thick * 0.6f));
  }
  const Vec3 both = ends.wayA + ends.wayB;
  for (size_t i = 0; i < n; ++i) {
    Vec3 off = space ? space->Out(line[i]) : Lerp(ends.wayA, ends.wayB, static_cast<float>(i) / static_cast<float>(n - 1));
    off = off + both * 0.15f;
    out[i] = off - ways[i] * Dot(off, ways[i]);
  }
  const size_t reach = std::max<size_t>(n / 16, 2);
  for (int pass = 0; pass < 3; ++pass) {
    std::vector<Vec3> now(n);
    for (size_t i = 0; i < n; ++i) {
      Vec3 sum;
      for (size_t j = i > reach ? i - reach : 0; j <= std::min(i + reach, n - 1); ++j) sum += out[j];
      now[i] = sum - ways[i] * Dot(sum, ways[i]);
      const float long0 = Length(now[i]);
      if (long0 > 1e-6f && pass == 2) now[i] = now[i] * (1 / long0);
    }
    out = std::move(now);
  }
  for (size_t i = 0; i < n; ++i)
    if (Length(out[i]) < 0.5f) out[i] = i ? out[i - 1] : ends.side;
  return out;
}

bool PartMaker::AddWire(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, bool flip, const std::vector<int>& roles, const std::vector<int>& armorRoles, const std::vector<int>& socketRoles, bool rough, RawPart* raw, MadePart* made, std::string* why) const {
  const float own = part.width > 0 ? part.width / piece.size[0] : part.size, pitch = piece.pitch * own, one = std::max(piece.size[0], piece.size[2]) * own * 0.5f;
  // several strands lie in a ring, the armour goes round all of them
  const KitPiece* armor = part.armor == "none" ? nullptr : kit.Piece(part.armor.empty() ? piece.armor : part.armor);
  const int strands = std::clamp(part.strands, 1, 7);
  const float ring = strands > 1 ? one * 0.97f / std::sin(3.14159265f / static_cast<float>(strands)) : 0, bundle = ring + one;
  const float fit = armor ? bundle * 2 / armor->fits * part.armorSize : 0, thick = armor ? std::max(bundle, std::max(armor->size[0], armor->size[2]) * 0.5f * fit) : bundle;
  const float foot0 = own * (bundle / one) * part.socketSize;
  const float stiff = part.stiff >= 0 ? part.stiff : piece.stiff, sag = part.sag >= 0 ? part.sag : piece.sag;
  const PaintPoint &first = points.front(), &last = points.back();
  if (points.size() < 2 || Length(last.at - first.at) * scale_ < thick * 2) return *why = "a wire needs two places apart from each other: its start and its end", false;
  const bool moves = first.bone != last.bone;
  const std::string plug = part.socket.empty() ? piece.socket : part.socket;
  const KitPiece* socket = plug.empty() || plug == "none" ? nullptr : kit.Piece(plug);
  if (!socket && !part.socket.empty() && plug != "none") return *why = "the kit " + kit.name + " has no piece \"" + plug + "\"", false;
  if (socket && socket->kind != "piece") return *why = "\"" + plug + "\" is no piece a wire can end in", false;
  UnitPart base;
  base.size = foot0, base.lift = part.lift;
  render::WireEnds ends;
  for (int end = 0; end < 2; ++end) {
    const PaintPoint& p = end ? last : first;
    const Vec3 to = points[end ? points.size() - 2 : 1].at - p.at;
    Vec3 up = to - p.normal * Dot(to, p.normal);  // (a socket's top end is toward where the wire goes)
    if (Length(up) < Length(to) * 1e-3f) up = Cross(p.normal, std::fabs(p.normal.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
    up = Normalize(up);
    const KitPiece& foot = socket ? *socket : piece;
    const float by = socket ? foot0 : own, wide = foot.size[0] * by, high = socket ? foot.size[1] * by : wide, tall = foot.size[2] * by * (socket ? 1.0f : 0.5f);
    const Frame f = Seat(p, Cross(up, p.normal) * (flip ? -1.0f : 1.0f), up, wide, high, tall, false);
    if (socket) AddPiece(*socket, base, f, wide, high, p.bone, flip, socketRoles, raw, nullptr);
    const Vec3 at = f.Place(0, 0, part.lift + (socket ? socket->mouth * foot0 : thick * 0.2f)), way = Normalize(f.Place(0, 0, 1) - f.Place(0, 0, 0));
    if (end) ends.b = at, ends.wayB = way;
    else ends.a = at, ends.wayA = way, ends.side = Normalize(f.across - way * Dot(f.across, way));
  }
  std::vector<Vec3> line;
  made->slack = part.slack >= 0 ? part.slack : 0.06f;
  if (moves) {
    // (as short as it can be, at rest and wherever its turrets turn it)
    render::MachinerySpec::Wire w;
    w.from = first.bone, w.to = last.bone, w.rest = ends;
    w.rest.a = ends.a * (1 / scale_), w.rest.b = ends.b * (1 / scale_);
    line.resize(33);
    auto tight = [&](const render::WireEnds& e) {
      render::WireLine(e, Length(e.b - e.a), sag, line.size(), line.data());
      return LongOf(line) * scale_;
    };
    const float least = tight(w.rest);
    if (part.slack < 0) {
      float most = least * 1.1f;
      for (const Turret& t : turrets)
        for (const BoneTurns& turns : TurnsOf(t)) {
          const std::vector<render::FrameBone> pose = Posed(*model_, turns);
          Vec3 at[2];
          render::Quat turn[2];
          BoneNow(*model_, pose, w.from, &at[0], &turn[0]), BoneNow(*model_, pose, w.to, &at[1], &turn[1]);
          most = std::max(most, tight(render::WireNow(w, model_->bones, at[0], turn[0], at[1], turn[1])) * 1.03f);
        }
      made->slack = most / least - 1;
    }
    line.resize(129);
    render::WireLine(ends, least * (1 + made->slack), sag, line.size(), line.data());
  } else if (rough) {
    const float out = Length(ends.b - ends.a) * 0.35f;  // an easy bow at rest, and its slack
    line.resize(65);
    for (size_t i = 0; i < line.size(); ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(line.size() - 1), u = 1 - t;
      line[i] = ends.a * (u * u * u) + (ends.a + ends.wayA * out) * (3 * u * u * t) + (ends.b + ends.wayB * out) * (3 * u * t * t) + ends.b * (t * t * t);
    }
    const float length = LongOf(line) * (1 + made->slack);
    line.resize(129);
    render::WireLine(ends, length, sag, line.size(), line.data());
  } else {
    line = FixedWire(ends, points, part, thick, stiff, sag, made);
  }
  const float length = LongOf(line);
  const int links = std::clamp(static_cast<int>(std::lround(length / pitch)), moves ? 3 : 1, 1500), bones = moves ? std::clamp(links, 3, 12) : 0;
  const int wire = static_cast<int>(made->wires.size());
  // each link bent along the line
  const std::vector<Vec3> even = Evenly(line, line.size());
  const size_t steps = even.size();
  std::vector<Vec3> xs(steps), ys(steps);
  for (size_t i = 0; i < steps; ++i) {
    ys[i] = Normalize(even[std::min(i + 1, steps - 1)] - even[i ? i - 1 : 0]);
    Vec3 x = ends.side;
    if (i) {  // (turned along with the bend, by the shortest way)
      const Vec3 axis = Cross(ys[i - 1], ys[i]);
      const float c = std::clamp(Dot(ys[i - 1], ys[i]), -0.9999f, 1.0f);
      x = xs[i - 1] * c + Cross(axis, xs[i - 1]) + axis * (Dot(axis, xs[i - 1]) / (1 + c));
    }
    x = x - ys[i] * Dot(x, ys[i]);
    xs[i] = Length(x) < 1e-6f ? Normalize(Cross(ys[i], std::fabs(ys[i].y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0})) : Normalize(x);
  }
  const float real = length / static_cast<float>(links), stretch = real / piece.pitch, apart = length / static_cast<float>(steps - 1);
  auto lay = [&](const KitMesh& mesh, float from, float stretch, float by, const std::vector<Vec3>& side, bool outward, const std::vector<int>& of, int bone, float angle, float turns, float off) {
    const uint32_t start = static_cast<uint32_t>(raw->at.size());
    for (Vec3 p : mesh.points) {
      const float at = (from + p.y * stretch) / apart;
      const size_t i = static_cast<size_t>(std::clamp(std::floor(at), 0.0f, static_cast<float>(steps - 2)));
      const float t = at - static_cast<float>(i), w = std::clamp(t, 0.0f, 1.0f);
      const Vec3 y = Normalize(Lerp(ys[i], ys[i + 1], w)), along = Lerp(side[i], side[i + 1], w), a = Normalize(along - y * Dot(along, y));
      const Vec3 x = outward ? Cross(y, a) * (flip ? -1.0f : 1.0f) : a, z = outward ? a : Cross(a, y) * (flip ? -1.0f : 1.0f);
      const float round = angle + turns * 6.2831853f * at / static_cast<float>(steps - 1), c = std::cos(round), s = std::sin(round), px = p.x * by + (outward ? 0 : off), pz = p.z * by;
      raw->Add(Lerp(even[i], even[i + 1], w) + y * ((t - w) * apart) + x * (px * c + pz * s) + z * (pz * c - px * s), bone);
    }
    for (size_t t = 0; t < mesh.triangles.size(); ++t) {
      const auto& c = mesh.triangles[t];
      raw->Face(start + c[0], start + c[1], start + c[2], of[static_cast<size_t>(mesh.roles[t])], flip);
    }
  };
  auto boneAt = [&](float far) { return moves ? MadePart::kLink + wire * 64 + std::clamp(static_cast<int>(far / length * static_cast<float>(bones)), 0, bones - 1) : first.bone; };
  for (int link = 0; link < links; ++link)
    for (int k = 0; k < strands; ++k)
      lay(piece.mesh, static_cast<float>(link) * real, stretch, own, xs, false, roles, moves ? MadePart::kLink + wire * 64 + std::min(link * bones / links, bones - 1) : first.bone,
          6.2831853f * static_cast<float>(k) / static_cast<float>(strands), strands > 1 ? part.twist : 0, ring);
  if (armor) {
    const std::vector<Vec3> out = Outward(even, ys, ends, thick, rough);
    const float each = armor->pitch * fit * part.armorLength, gap = std::clamp(part.armorGap > -8 ? part.armorGap : armor->gap / armor->pitch, -0.8f, 20.0f);
    const int count = std::clamp(static_cast<int>(std::lround(length / (each * (1 + gap)))), 1, 1500);
    const float step = length / static_cast<float>(count), now = std::min(step / (1 + gap), each * 1.5f);
    for (int i = 0; i < count; ++i)
      lay(armor->mesh, (static_cast<float>(i) + 0.5f) * step - now * 0.5f, now / armor->pitch, fit, out, true, armorRoles, boneAt((static_cast<float>(i) + 0.5f) * step), part.armorTurn * 3.14159265f / 180, 0, 0);
    made->pieces += count;
  }
  if (moves) {
    MadePart::Wire w;
    w.from = first.bone, w.to = last.bone, w.rest = ends, w.length = length / scale_, w.sag = sag, w.thick = thick / scale_, w.links = bones;
    w.rest.a = ends.a * (1 / scale_), w.rest.b = ends.b * (1 / scale_);
    made->wires.push_back(w);
  }
  made->lines.emplace_back();
  for (size_t i = 0; i < steps; i += std::max<size_t>(steps / 48, 1)) made->lines.back().push_back({first.bone, even[i] * (1 / scale_), ends.wayA, i == 0});
  made->lines.back().push_back({last.bone, even.back() * (1 / scale_), ends.wayB, false});
  made->pieces += links * strands;
  made->length = std::max(made->length, length);
  return true;
}

static render::MachinerySpec::Wire SpecOf(const MadePart::Wire& w) {
  render::MachinerySpec::Wire out;
  out.from = w.from, out.to = w.to, out.rest = w.rest, out.length = w.length, out.sag = w.sag;
  return out;
}

std::vector<Vec3> PosedWire(const MadePart::Wire& w, const render::Model& model, const std::vector<render::FrameBone>& pose, size_t count, float* length) {
  Vec3 at[2];
  render::Quat turn[2];
  BoneNow(model, pose, w.from, &at[0], &turn[0]), BoneNow(model, pose, w.to, &at[1], &turn[1]);
  std::vector<Vec3> line(count);
  render::WireLine(render::WireNow(SpecOf(w), model.bones, at[0], turn[0], at[1], turn[1]), w.length, w.sag, count, line.data());
  if (length) *length = LongOf(line);
  const render::ModelBone& from = model.bones[static_cast<size_t>(w.from)];
  for (Vec3& p : line) p = (at[0] + Rotate(turn[0], Rotate(Conjugate(from.rotation), p - from.position))) * model.scale;
  return line;
}

std::vector<Vec3> PosedCorners(const MadePart& part, const render::Model& model, const std::vector<render::FrameBone>& pose) {
  std::vector<Vec3> out;
  out.reserve(part.corners.size());
  if (pose.empty()) {
    for (const MadePart::Corner& c : part.corners) out.push_back(c.at);
    return out;
  }
  struct Laid {
    Vec3 at;
    render::Quat by;
    std::vector<render::WireJoint> rest, now;
  };
  std::vector<Laid> wires;
  for (const MadePart::Wire& w : part.wires) {
    Laid k;
    Vec3 to;
    render::Quat turn, toTurn;
    BoneNow(model, pose, w.from, &k.at, &turn), BoneNow(model, pose, w.to, &to, &toTurn);
    k.by = Mul(turn, Conjugate(model.bones[static_cast<size_t>(w.from)].rotation));
    k.rest.resize(static_cast<size_t>(w.links)), k.now = k.rest;
    render::WireJoints(w.rest, w.length, w.sag, k.rest.size(), k.rest.data());
    render::WireJoints(render::WireNow(SpecOf(w), model.bones, k.at, turn, to, toTurn), w.length, w.sag, k.now.size(), k.now.data());
    wires.push_back(std::move(k));
  }
  for (const MadePart::Corner& c : part.corners) {
    const Vec3 p = c.at * (1 / model.scale);
    const int own = c.bone >= MadePart::kWheel ? part.wheels[static_cast<size_t>(c.bone - MadePart::kWheel)].bone : c.bone;  // [treads]
    if (own >= MadePart::kLink) {
      const size_t w = static_cast<size_t>(c.bone - MadePart::kLink) / 64, link = static_cast<size_t>(c.bone - MadePart::kLink) % 64;
      const Laid& k = wires[w];
      const Vec3 q = k.now[link].at + Rotate(Mul(k.now[link].turn, Conjugate(k.rest[link].turn)), p - k.rest[link].at);
      out.push_back((k.at + Rotate(k.by, q - model.bones[static_cast<size_t>(part.wires[w].from)].position)) * model.scale);
      continue;
    }
    Vec3 at;
    render::Quat turn;
    BoneNow(model, pose, own, &at, &turn);
    const render::ModelBone& rest = model.bones[static_cast<size_t>(std::clamp(own, 0, static_cast<int>(model.bones.size()) - 1))];
    out.push_back((at + Rotate(turn, Rotate(Conjugate(rest.rotation), p - rest.position))) * model.scale);
  }
  return out;
}

std::vector<render::ModelBone> LinkBones(const MadePart::Wire& w, const std::string& name) {
  std::vector<render::WireJoint> joints(static_cast<size_t>(w.links));
  render::WireJoints(w.rest, w.length, w.sag, joints.size(), joints.data());
  std::vector<render::ModelBone> out;
  for (const render::WireJoint& j : joints) out.push_back({name + "_" + std::to_string(out.size() + 1), w.from, j.at, j.turn});
  return out;
}

std::vector<render::FrameBone> PosedLinks(const MadePart::Wire& w, const render::Model& model, const std::vector<render::FrameBone>& pose) {
  Vec3 at[2];
  render::Quat turn[2];
  BoneNow(model, pose, w.from, &at[0], &turn[0]), BoneNow(model, pose, w.to, &at[1], &turn[1]);
  std::vector<render::WireJoint> joints(static_cast<size_t>(w.links));
  render::WireJoints(render::WireNow(SpecOf(w), model.bones, at[0], turn[0], at[1], turn[1]), w.length, w.sag, joints.size(), joints.data());
  const render::ModelBone& from = model.bones[static_cast<size_t>(w.from)];
  const render::Quat by = Mul(turn[0], Conjugate(from.rotation));
  std::vector<render::FrameBone> out;
  for (const render::WireJoint& j : joints) {
    const Vec3 p = (at[0] + Rotate(by, j.at - from.position)) * model.scale;
    const render::Quat q = Mul(by, j.turn);
    render::FrameBone f;
    f.position[0] = p.x, f.position[1] = p.y, f.position[2] = p.z;
    f.orientation[0] = q.x, f.orientation[1] = q.y, f.orientation[2] = q.z, f.orientation[3] = q.w;
    out.push_back(f);
  }
  return out;
}

std::vector<PartTrouble> CheckParts(const std::vector<std::shared_ptr<const MadePart>>& parts, const render::UnitSurface& surface, const render::Model& model, const std::vector<Turret>& turrets) {
  // what moves as one: by the turret bone each bone hangs on (-1: the hull)
  std::set<std::string> turning;
  for (const Turret& t : turrets) turning.insert(t.yaw), turning.insert(t.pitch);
  auto lower = [](std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
  };
  std::vector<int> group(std::max<size_t>(model.bones.size(), 256), -1);
  for (size_t i = 0; i < model.bones.size(); ++i) {
    const int up = model.bones[i].parent;
    group[i] = turning.contains(lower(model.bones[i].name)) ? static_cast<int>(i) : up >= 0 && static_cast<size_t>(up) < i ? group[static_cast<size_t>(up)] : -1;
  }
  struct Solid {
    int group;
    std::unique_ptr<PartSpace> space;
  };
  std::vector<Solid> solids;
  const float extent = Length(model.boundsMax - model.boundsMin) * model.scale;
  for (int g : std::set<int>(group.begin(), group.end())) {
    Vec3 low{1e30f, 1e30f, 1e30f}, high = low * -1.0f;
    for (size_t i = 0; i < surface.points.size(); ++i)
      if (group[surface.bones[i]] == g) low = Least(low, surface.points[i] * model.scale), high = Most(high, surface.points[i] * model.scale);
    if (low.x > high.x) continue;
    const float cell = std::max(Length(high - low) / 130, extent / 400);
    const Vec3 room{cell * 3, cell * 3, cell * 3};
    solids.push_back({g, std::make_unique<PartSpace>(surface, model.scale, low - room, high + room, cell, nullptr, [&group, g](int bone) { return group[static_cast<size_t>(bone)] == g; })});
  }
  auto nameOf = [&](int g) { return g < 0 ? std::string("the hull") : model.bones[static_cast<size_t>(g)].name; };
  // how deep a place is in a solid, as it is posed
  auto deep = [&](const Solid& s, Vec3 p, const std::vector<render::FrameBone>& pose) {
    if (s.group >= 0 && !pose.empty()) {
      Vec3 at;
      render::Quat turn;
      BoneNow(model, pose, s.group, &at, &turn);
      const render::ModelBone& rest = model.bones[static_cast<size_t>(s.group)];
      p = rest.position * model.scale + Rotate(rest.rotation, Rotate(Conjugate(turn), p - at * model.scale));
    }
    return -s.space->Away(p);
  };
  std::vector<PartTrouble> found;
  auto tell = [&](uint32_t part, const std::string& what, const BoneTurns& pose, Vec3 at, float by) {
    for (PartTrouble& t : found)
      if (t.part == part && t.what == what) {
        if (by > t.by) t.pose = pose, t.at = at, t.by = by;
        return;
      }
    found.push_back({part, what, pose, at, by});
  };
  std::map<std::pair<size_t, size_t>, float> before;  // (what is in there at rest already)
  auto look = [&](const BoneTurns& turns, bool rest) {
    const std::vector<render::FrameBone> pose = Posed(model, turns);
    // (how deep the unit's own barrels go into the rest of it there: a part that goes no deeper is not to blame)
    std::vector<float> own(solids.size(), 0);
    if (!pose.empty() && solids.size() > 1)
      for (size_t i = 0; i < surface.points.size(); i += std::max<size_t>(surface.points.size() / 1500, 1)) {
        const int g = group[surface.bones[i]];
        if (g < 0) continue;
        Vec3 at;
        render::Quat turn;
        BoneNow(model, pose, g, &at, &turn);
        const render::ModelBone& still = model.bones[static_cast<size_t>(g)];
        const Vec3 from = surface.points[i] * model.scale, now = at * model.scale + Rotate(turn, Rotate(Conjugate(still.rotation), from - still.position * model.scale));
        for (size_t j = 0; j < solids.size(); ++j) {
          if (solids[j].group == g) continue;
          const float by = deep(solids[j], now, pose);
          if (by > own[j] && by < 1e8f && by > std::max(deep(solids[j], from, {}), 0.0f) + extent * 0.004f) own[j] = by;
        }
      }
    for (size_t k = 0; k < parts.size(); ++k) {
      const MadePart& part = *parts[k];
      for (const MadePart::Wire& w : part.wires) {
        float length = 0;
        constexpr size_t kPlaces = 41;
        const std::vector<Vec3> line = PosedWire(w, model, pose, kPlaces, &length);
        if (length > w.length * 1.03f) tell(part.of.id, "it is too short", turns, line[kPlaces / 2], (length / w.length - 1) * 100);
        const float thick = w.thick * model.scale;
        for (size_t j = 0; j < solids.size(); ++j)
          for (size_t i = 4; i + 4 < kPlaces; ++i)
            if (const float by = deep(solids[j], line[i], pose); by > std::max(thick * 0.5f, own[j]) && by < 1e8f) tell(part.of.id, "it goes into " + nameOf(solids[j].group), turns, line[i], by);
      }
      if (solids.size() < 2 || part.corners.empty()) continue;
      const std::vector<Vec3> corners = PosedCorners(part, model, pose);
      const size_t step = std::max<size_t>(corners.size() / 300, 1);
      for (size_t i = 0; i < corners.size(); i += step) {
        const int bone = part.corners[i].bone;
        if (bone >= MadePart::kLink) continue;
        for (size_t j = 0; j < solids.size(); ++j) {
          if (solids[j].group == group[static_cast<size_t>(bone)]) continue;
          const float by = deep(solids[j], corners[i], pose);
          float& was = before[{k * 1000000 + i, j}];
          if (rest) was = std::max(by, 0.0f);
          else if (by < 1e8f && by > std::max(was + extent * 0.004f, own[j])) tell(part.of.id, "it goes into " + nameOf(solids[j].group), turns, corners[i], by);
        }
      }
    }
  };
  look({}, true);
  for (const Turret& t : turrets)
    for (const BoneTurns& turns : TurnsOf(t)) look(turns, false);
  return found;
}

}  // namespace maptool
