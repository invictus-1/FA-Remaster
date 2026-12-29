// The entity grid (engine-ref rect_queries.md); see entity_grid.h.
#include "sim/entity_grid.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/log.h"
#include "core/trace.h"
#include "core/sim_heap.h"
#include <unordered_set>

#include "core/workers.h"
#include "sim/collision.h"
#include "sim/sim.h"
#include "sim/terrain.h"
#include "sim/units.h"

namespace moho {

namespace {
int ListOf(const Entity* e) {
  if (e->kind == Entity::Kind::Unit) return 0;
  if (e->kind == Entity::Kind::Prop) return 1;
  if (e->kind == Entity::Kind::Blip) return -1;  // (a recon blip has no primitive of its own here)
  return 2;  // shells (0x400), shields, beams and script entities (0x800): the third list
}
}  // namespace

void EntityGrid::Init(int mapW, int mapH) {
  w_ = std::max(1, mapW >> 2);
  h_ = std::max(1, mapH >> 2);
  shift_ = 0;
  while ((2 << shift_) <= w_) ++shift_;  // (bsr)
  mask_ = static_cast<uint32_t>(w_) * static_cast<uint32_t>(h_) - 1u;
  for (auto& l : lists_) l.assign(static_cast<size_t>(w_) * h_, {});
  for (uint64_t& v : version_) ++v;
}

void EntityGrid::Remove(Entity* e) {
  int k = ListOf(e);
  if (k < 0 || !e->gridW || !e->gridH) {
    e->gridW = e->gridH = 0;
    return;
  }
  ++version_[k];
  for (int z = e->gridZ0; z < e->gridZ0 + e->gridH; ++z)
    for (int x = e->gridX0; x < e->gridX0 + e->gridW; ++x) {
      auto& c = lists_[k][Cell(x, z)];
      auto it = std::find(c.begin(), c.end(), e);
      if (it != c.end()) c.erase(it);
    }
  e->gridW = e->gridH = 0;
}

void EntityGrid::Place(Entity* e, int cx0, int cz0, int w, int h) {
  int k = ListOf(e);
  if (k < 0 || !w_) return;
  if (capped_) w = std::min(w, 2 * w_), h = std::min(h, 2 * h_);  // (SetCapped)
  if (w <= 0 || h <= 0) cx0 = cz0 = w = h = 0;
  if (cx0 == e->gridX0 && cz0 == e->gridZ0 && w == e->gridW && h == e->gridH) return;
  Remove(e);
  ++version_[k];
  e->gridX0 = static_cast<uint16_t>(cx0);
  e->gridZ0 = static_cast<uint16_t>(cz0);
  e->gridW = static_cast<uint16_t>(w);
  e->gridH = static_cast<uint16_t>(h);
  // (every cell of the span, through the mask: an entity off the map, an aircraft past its edge, is in the lists of
  // the cells its index aliases. Seen (probe mp1_7224): MP1 7223, army 3's spy plane 0x300090 (a SizeSphere of 2.7)
  // flies at x 1033 over the 1024 map; army 0's Coronas' shells cross its sphere and the original's line march finds
  // it, both hit and it dies at 7224. Ours left it out of every cell and the shells flew through it.)
  for (int z = cz0; z < cz0 + h; ++z)
    for (int x = cx0; x < cx0 + w; ++x) {
      std::vector<Entity*>& l = lists_[k][Cell(x, z)];
      if (!canonical_) {
        l.push_back(e);
      } else {  // (parallel order: by creation, the youngest at the head, whenever it was placed)
        l.insert(std::upper_bound(l.begin(), l.end(), e, [](const Entity* a, const Entity* b) { return a->handle < b->handle; }), e);
      }
    }
}

void EntityGrid::SetCanonical(bool c) {
  if (c && !canonical_)
    for (auto& kind : lists_)
      for (auto& l : kind) std::sort(l.begin(), l.end(), [](const Entity* a, const Entity* b) { return a->handle < b->handle; });
  canonical_ = c;
}

bool EntityGrid::TakeMove(Entity* e, int cx0, int cz0, int w, int h, Move* m) const {
  // (Place's tests, in its order)
  const int k = ListOf(e);
  if (k < 0 || !w_) return false;
  if (capped_) w = std::min(w, 2 * w_), h = std::min(h, 2 * h_);  // (SetCapped)
  if (w <= 0 || h <= 0) cx0 = cz0 = w = h = 0;
  if (cx0 == e->gridX0 && cz0 == e->gridZ0 && w == e->gridW && h == e->gridH) return false;
  m->e = e;
  m->k = static_cast<uint8_t>(k);
  if (e->gridW && e->gridH) {  // (Remove takes the entity out only then)
    m->ox0 = e->gridX0, m->oz0 = e->gridZ0, m->ow = e->gridW, m->oh = e->gridH;
  } else {
    m->ox0 = m->oz0 = m->ow = m->oh = 0;
  }
  m->nx0 = static_cast<uint16_t>(cx0), m->nz0 = static_cast<uint16_t>(cz0);
  m->nw = static_cast<uint16_t>(w), m->nh = static_cast<uint16_t>(h);
  // (Remove zeroes the width and height, Place then sets all four)
  e->gridX0 = m->nx0, e->gridZ0 = m->nz0, e->gridW = m->nw, e->gridH = m->nh;
  return true;
}

bool EntityGrid::SpanIndexRange(int x0, int z0, int w, int h, uint32_t* first, uint32_t* last) const {
  // Cell's index ((z << shift) + x) & mask grows with x and with z while it stays below the mask: then the span's
  // first and last cells bound every cell of it. Past the mask the index wraps (a span off the map's far edge).
  // (and only when the mask is all ones: Cell ANDs with mask_ = W*H-1, which is the identity below it only for a power
  // of two; another size would alias cells inside the span, so then every band is asked)
  if ((mask_ & (mask_ + 1u)) != 0) return false;
  if (w <= 0 || h <= 0 || x0 < 0 || z0 < 0) return false;
  const uint64_t lo = (static_cast<uint64_t>(z0) << shift_) + static_cast<uint64_t>(x0);
  const uint64_t hi = (static_cast<uint64_t>(z0 + h - 1) << shift_) + static_cast<uint64_t>(x0 + w - 1);
  if (hi > mask_) return false;
  *first = static_cast<uint32_t>(lo);
  *last = static_cast<uint32_t>(hi);
  return true;
}

void EntityGrid::RemoveMoved(const Move& m, size_t lo, size_t hi) {
  if (!m.ow || !m.oh) return;
  uint32_t f, l;
  if (SpanIndexRange(m.ox0, m.oz0, m.ow, m.oh, &f, &l) && (l < lo || f >= hi)) return;
  auto& kind = lists_[m.k];
  for (int z = m.oz0; z < m.oz0 + m.oh; ++z)  // (as Remove, each cell of the span through Cell)
    for (int x = m.ox0; x < m.ox0 + m.ow; ++x) {
      const size_t idx = Cell(x, z);
      if (idx < lo || idx >= hi) continue;
      auto& c = kind[idx];
      auto it = std::find(c.begin(), c.end(), m.e);
      if (it != c.end()) c.erase(it);
    }
}

void EntityGrid::InsertMoved(const Move& m, size_t lo, size_t hi) {
  if (!m.nw || !m.nh) return;
  uint32_t f, l;
  if (SpanIndexRange(m.nx0, m.nz0, m.nw, m.nh, &f, &l) && (l < lo || f >= hi)) return;
  auto& kind = lists_[m.k];
  Entity* e = m.e;
  for (int z = m.nz0; z < m.nz0 + m.nh; ++z)  // (as Place's loop)
    for (int x = m.nx0; x < m.nx0 + m.nw; ++x) {
      const size_t idx = Cell(x, z);
      if (idx < lo || idx >= hi) continue;
      std::vector<Entity*>& c = kind[idx];
      if (!canonical_) {
        c.push_back(e);
      } else {
        c.insert(std::upper_bound(c.begin(), c.end(), e, [](const Entity* a, const Entity* b) { return a->handle < b->handle; }), e);
      }
    }
}

size_t EntityGrid::UnsortedCells() const {
  size_t n = 0;
  for (const auto& kind : lists_)
    for (const auto& c : kind)
      if (!std::is_sorted(c.begin(), c.end(), [](const Entity* a, const Entity* b) { return a->handle < b->handle; })) ++n;
  return n;
}

bool EntityGrid::SameAs(const EntityGrid& o) const {
  if (w_ != o.w_ || h_ != o.h_ || shift_ != o.shift_ || mask_ != o.mask_ || canonical_ != o.canonical_) return false;
  for (int k = 0; k < 3; ++k)
    if (version_[k] != o.version_[k] || lists_[k] != o.lists_[k]) return false;
  return true;
}

namespace {
// Which entities a walk of the cells has taken: a mark on the entity, or, where think spaces walk at the same time
// (sim/think.h), a list of the walk's own.
struct Marks {
  const bool own = InParallelTask();
  std::unordered_set<const Entity*> seen;
  bool First(Entity* e) {
    if (own) return seen.insert(e).second;
    if (e->gridMark) return false;
    return e->gridMark = true;
  }
  void End(const std::vector<Entity*>& out) {
    if (!own)
      for (Entity* e : out) e->gridMark = false;
  }
};
}  // namespace

void EntityGrid::Gather(float x0, float z0, float x1, float z1, int mask, std::vector<Entity*>* out) {
  Marks mark;
  out->clear();
  if (!w_) return;
  // Rect2fToInt16: truncation, the far end rounded up to whole cells, at least one cell
  auto span = [](float a0, float a1, int* c0, int* n) {
    int t0 = static_cast<int>(a0), t1 = static_cast<int>(a1);
    *c0 = std::clamp(t0 >> 2, 0, 0xffff);
    *n = std::clamp(((t1 + 3) >> 2) - *c0, 1, 0xffff - *c0);
  };
  int cx0, cz0, w, h;
  span(x0, x1, &cx0, &w);
  span(z0, z1, &cz0, &h);
  int cols = std::min(w, w_ - cx0), rows = std::min(h, h_ - cz0);
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c) {
      size_t idx = static_cast<size_t>(cz0 + r) * w_ + (cx0 + c);
      for (int k = 0; k < 2; ++k) {
        if (!(mask & (1 << k))) continue;
        const auto& l = lists_[k][idx];
        for (auto it = l.rbegin(); it != l.rend(); ++it)
          if (mark.First(*it)) out->push_back(*it);
      }
      // the third list, after the units and the props of the cell, each entry asked for its own kind (0x4fd177)
      if (mask & 12) {
        const auto& l = lists_[2][idx];
        for (auto it = l.rbegin(); it != l.rend(); ++it) {
          if (!(mask & ((*it)->kind == Entity::Kind::Projectile ? 4 : 8))) continue;
          if (mark.First(*it)) out->push_back(*it);
        }
      }
    }
  mark.End(*out);
}

void EntityGrid::GatherBox(float x0, float z0, float x1, float z1, int mask, std::vector<Entity*>* out) {
  Marks mark;
  out->clear();
  if (!w_) return;
  auto span = [](float lo, float hi, int* c0, int* n) {
    int f = static_cast<int>(std::floor(lo)), c = static_cast<int>(std::ceil(hi));
    *c0 = std::clamp(f >> 2, 0, 0xffff);
    *n = std::clamp(((c + 3) >> 2) - *c0, 0, 0xffff - *c0);
  };
  int cx0, cz0, w, h;
  span(x0, x1, &cx0, &w);
  span(z0, z1, &cz0, &h);
  int cols = std::min(w, w_ - cx0), rows = std::min(h, h_ - cz0);
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c) {
      size_t idx = static_cast<size_t>(cz0 + r) * w_ + (cx0 + c);
      for (int k = 0; k < 2; ++k) {
        if (!(mask & (1 << k))) continue;
        const auto& l = lists_[k][idx];
        for (auto it = l.rbegin(); it != l.rend(); ++it)
          if (mark.First(*it)) out->push_back(*it);
      }
      // the third list, after the units and the props of the cell, each entry asked for its own kind (0x4fd177)
      if (mask & 12) {
        const auto& l = lists_[2][idx];
        for (auto it = l.rbegin(); it != l.rend(); ++it) {
          if (!(mask & ((*it)->kind == Entity::Kind::Projectile ? 4 : 8))) continue;
          if (mark.First(*it)) out->push_back(*it);
        }
      }
    }
  mark.End(*out);
}

void EntityGrid::GatherBoxNoMarks(float x0, float z0, float x1, float z1, int mask, std::vector<Entity*>* out) const {
  out->clear();
  if (!w_) return;
  auto span = [](float lo, float hi, int* c0, int* n) {
    int f = static_cast<int>(std::floor(lo)), c = static_cast<int>(std::ceil(hi));
    *c0 = std::clamp(f >> 2, 0, 0xffff);
    *n = std::clamp(((c + 3) >> 2) - *c0, 0, 0xffff - *c0);
  };
  int cx0, cz0, w, h;
  span(x0, x1, &cx0, &w);
  span(z0, z1, &cz0, &h);
  int cols = std::min(w, w_ - cx0), rows = std::min(h, h_ - cz0);
  // the asked lists' entries under the rect (each entity once, where it is first met): a short list is checked by a
  // look through what was found; a long one through this thread's own table (open addressing on the entity's address,
  // emptied after the call by the slots it used)
  size_t total = 0;
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c) {
      size_t idx = static_cast<size_t>(cz0 + r) * w_ + (cx0 + c);
      for (int k = 0; k < 2; ++k)
        if (mask & (1 << k)) total += lists_[k][idx].size();
      if (mask & 12) total += lists_[2][idx].size();
    }
  if (!total) return;
  static thread_local simheap::Kept<std::vector<const Entity*>> seenKept;
  std::vector<const Entity*>& seen = seenKept.Get();
  static thread_local simheap::Kept<std::vector<size_t>> usedKept;
  std::vector<size_t>& used = usedKept.Get();
  const bool table = total > 24;
  size_t m = 0;
  if (table) {
    size_t cap = 64;
    while (cap < 2 * total) cap <<= 1;
    if (seen.size() < cap) seen.assign(cap, nullptr);
    m = cap - 1;
    used.clear();
  }
  auto add = [&](Entity* e) {
    if (!table) {
      for (Entity* f : *out)
        if (f == e) return;
      out->push_back(e);
      return;
    }
    size_t hsh = (reinterpret_cast<uintptr_t>(e) >> 4) * 0x9E3779B97F4A7C15ull;
    for (size_t i = (hsh >> 20) & m;; i = (i + 1) & m) {
      if (seen[i] == e) return;
      if (!seen[i]) {
        seen[i] = e;
        used.push_back(i);
        out->push_back(e);
        return;
      }
    }
  };
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c) {
      size_t idx = static_cast<size_t>(cz0 + r) * w_ + (cx0 + c);
      for (int k = 0; k < 2; ++k) {
        if (!(mask & (1 << k))) continue;
        const auto& l = lists_[k][idx];
        for (auto it = l.rbegin(); it != l.rend(); ++it) add(*it);
      }
      if (mask & 12) {
        const auto& l = lists_[2][idx];
        for (auto it = l.rbegin(); it != l.rend(); ++it)
          if (mask & ((*it)->kind == Entity::Kind::Projectile ? 4 : 8)) add(*it);
      }
    }
  if (table)
    for (size_t i : used) seen[i] = nullptr;
}

EntityGrid::Box EntityGrid::BoxCells(float x0, float z0, float x1, float z1) const {
  Box b;
  if (!w_) return b;
  auto span = [](float lo, float hi, int* c0, int* n) {  // (as GatherBox: func_AABoxToRect 0x4fcbe0)
    int f = static_cast<int>(std::floor(lo)), c = static_cast<int>(std::ceil(hi));
    *c0 = std::clamp(f >> 2, 0, 0xffff);
    *n = std::clamp(((c + 3) >> 2) - *c0, 0, 0xffff - *c0);
  };
  int w, h;
  span(x0, x1, &b.cx0, &w);
  span(z0, z1, &b.cz0, &h);
  b.cols = std::min(w, w_ - b.cx0);
  b.rows = std::min(h, h_ - b.cz0);
  return b;
}

bool EntityGrid::BoxOrderKey(const Entity* e, const Box& b, uint64_t* key) const {
  if (!w_ || b.cols <= 0 || b.rows <= 0 || !e->gridW || !e->gridH || ListOf(e) != 0) return false;
  // e's place in the list of the cell idx, counted from the head (the back), if it stands there
  auto place = [&](size_t idx, uint64_t* k) {
    const auto& l = lists_[0][idx];
    uint32_t n = 0;
    for (auto it = l.rbegin(); it != l.rend(); ++it, ++n)
      if (*it == e) {
        *k = (static_cast<uint64_t>(idx) << 32) | n;
        return true;
      }
    return false;
  };
  const int x0 = e->gridX0, z0 = e->gridZ0, x1 = x0 + e->gridW, z1 = z0 + e->gridH;
  // The usual case: the span lies on the map and a cell's index is plainly z * W + x (W and W * H powers of two, so
  // Cell's shift and mask change nothing). Then the unit stands in its span's cells and in no other, and the rect's
  // first cell that holds it, row by row, is the span's first cell under the rect.
  if (x1 <= w_ && z1 <= h_ && (1 << shift_) == w_ && ((mask_ + 1u) & mask_) == 0u) {
    const int cx = std::max(x0, b.cx0), cz = std::max(z0, b.cz0);
    if (cx >= x1 || cz >= z1 || cx >= b.cx0 + b.cols || cz >= b.cz0 + b.rows) return false;
    if (place(static_cast<size_t>(cz) * w_ + cx, key)) return true;
  }
  // Any span (off the map's edge, or a map whose index wraps): every cell it is registered in, as Place has it, and
  // of those under the rect the one GatherBox comes to first.
  bool found = false;
  uint64_t best = 0;
  for (int z = z0; z < z1; ++z)
    for (int x = x0; x < x1; ++x) {
      const size_t idx = Cell(x, z);
      const int row = static_cast<int>(idx / static_cast<size_t>(w_)), col = static_cast<int>(idx % static_cast<size_t>(w_));
      if (row < b.cz0 || row >= b.cz0 + b.rows || col < b.cx0 || col >= b.cx0 + b.cols) continue;
      if (found && idx >= (best >> 32)) continue;
      uint64_t k;
      if (place(idx, &k)) {
        best = k;
        found = true;
      }
    }
  *key = best;
  return found;
}

void EntityGrid::GatherUnitsBox(float x0, float z0, float x1, float z1, std::vector<Entity*>* out) const {
  out->clear();
  if (!w_) return;
  auto span = [](float lo, float hi, int* c0, int* n) {  // (as GatherBox: func_AABoxToRect 0x4fcbe0)
    int f = static_cast<int>(std::floor(lo)), c = static_cast<int>(std::ceil(hi));
    *c0 = std::clamp(f >> 2, 0, 0xffff);
    *n = std::clamp(((c + 3) >> 2) - *c0, 0, 0xffff - *c0);
  };
  int cx0, cz0, w, h;
  span(x0, x1, &cx0, &w);
  span(z0, z1, &cz0, &h);
  int cols = std::min(w, w_ - cx0), rows = std::min(h, h_ - cz0);
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c) {
      const int cx = cx0 + c, cz = cz0 + r;
      const auto& l = lists_[0][static_cast<size_t>(cz) * w_ + cx];
      for (auto it = l.rbegin(); it != l.rend(); ++it) {
        const Entity* e = *it;
        // (an entry another cell's index wrapped onto (Cell) is taken here only if this happens to be that cell; it
        // lies outside the unit's span, and the callers' GridFindsInBox turns it away)
        if (cx != std::max<int>(e->gridX0, cx0) || cz != std::max<int>(e->gridZ0, cz0)) continue;
        out->push_back(*it);
      }
    }
}

void EntityGrid::GatherLine(float fromX, float fromZ, float toX, float toZ, std::vector<Entity*>* out) {
  out->clear();
  if (!w_) return;
  // 0x40d860: both axes mirrored so that the march runs upward, from the segment's start to its end
  const float ax = toX * 0.25f, az = toZ * 0.25f, bx = fromX * 0.25f, bz = fromZ * 0.25f;
  float sx, ex, sz, ez;
  int mx = 0, mz = 0;
  if (ax >= bx) {
    sx = bx;
    ex = ax;
  } else {
    sx = -0.0f - bx;
    ex = -0.0f - ax;
    mx = -1;
  }
  if (az >= bz) {
    sz = bz;
    ez = az;
  } else {
    sz = -0.0f - bz;
    ez = -0.0f - az;
    mz = -1;
  }
  if (!(sx == sx) || !(ex == ex) || !(sz == sz) || !(ez == ez)) return;
  const float dx = ex - sx, dz = ez - sz;
  int ix = static_cast<int>(std::floor(sx)), iz = static_cast<int>(std::floor(sz));
  Marks mark;
  for (int guard = 0; guard < 200000; ++guard) {
    if (static_cast<float>(ix) > ex || static_cast<float>(iz) > ez) break;
    const int cx = ix ^ mx, cz = iz ^ mz;
    {  // (0x4fd2a2..0x4fd2be: ((cz << shift) + cx) & mask, no bounds)
      const size_t idx = Cell(cx, cz);
      for (int k : {2, 0}) {  // (0x4fd2c1: the third list first, then the units)
        const auto& l = lists_[k][idx];
        for (auto it = l.rbegin(); it != l.rend(); ++it)
          if (mark.First(*it)) out->push_back(*it);
      }
    }
    // 0x4fd368: the cell border the line reaches first; on a tie the z step
    const float tx = (static_cast<float>(ix + 1) - ex) * dz, tz = (static_cast<float>(iz + 1) - ez) * dx;
    if (tz > tx) ++ix;
    else ++iz;
  }
  mark.End(*out);
}

namespace {
// GridUpdate's span: the cells of e's collision shape (skirt-wide for a unit's box when widened); the entity's own
// gridSeen / gridPos / gridOri are written, nothing else (step 5.5: on the worker pool in parallel order)
struct GridSpan {
  int x0 = 0, z0 = 0, w = 0, h = 0;
};
GridSpan SpanOf(Entity* e, bool widened) {
  e->gridSeen = true;
  e->gridPos = e->position;
  e->gridOri = e->orientation;
  WorldShape ws;
  if (!GetWorldShape(e, &ws)) return {};
  if (widened && ws.type == ShapeType::Box && e->kind == Entity::Kind::Unit) {
    const UnitBpData* d = static_cast<Unit*>(e)->bpData;
    if (d) {
      ws.half.x = 0.5f * std::max(d->sizeX, std::fabs(d->skirtOffsetX) + d->skirtSizeX);
      ws.half.z = 0.5f * std::max(d->sizeZ, std::fabs(d->skirtOffsetZ) + d->skirtSizeZ);
    }
  }
  Vec3 mn, mx;
  ShapeBounds(ws, &mn, &mx);
  auto span = [](float lo, float hi, int* c0, int* n) {
    int f = static_cast<int>(std::floor(lo)), c = static_cast<int>(std::ceil(hi));
    *c0 = std::clamp(f >> 2, 0, 0xffff);
    *n = std::clamp(((c + 3) >> 2) - *c0, 0, 0xffff - *c0);
  };
  GridSpan s;
  span(mn.x, mx.x, &s.x0, &s.w);
  span(mn.z, mx.z, &s.z0, &s.h);
  return s;
}
}  // namespace

void GridUpdate(Sim& sim, Entity* e, bool widened) {
  if (e->kind == Entity::Kind::Blip) return;
  // (a prop moved: the views' prop grid, Sim::ForPropsInRect, takes its new place when next read; only the views read
  // that grid. Without this a prop a script moved, or a falling tree, was looked up in its first cell)
  if (e->kind == Entity::Kind::Prop) sim.MarkPropsMoved(), sim.NotePropTouched(e);
  EntityGrid& g = sim.entityGrid();
  if (!g.ready()) return;
  const GridSpan s = SpanOf(e, widened);
  g.Place(e, s.x0, s.z0, s.w, s.h);
}

void GridRemove(Sim& sim, Entity* e) { sim.entityGrid().Remove(e); }

bool GridFindsInBox(Sim& sim, const Entity* e, float x0, float z0, float x1, float z1) {
  if (!sim.entityGrid().ready()) return true;  // (no map: nothing to go by)
  if (!e->gridW || !e->gridH) return false;
  auto lo = [](float v) { return std::clamp(static_cast<int>(std::floor(v)) >> 2, 0, 0xffff); };
  auto hi = [](float v) { return (static_cast<int>(std::ceil(v)) + 3) >> 2; };
  return e->gridX0 < hi(x1) && lo(x0) < e->gridX0 + e->gridW && e->gridZ0 < hi(z1) && lo(z0) < e->gridZ0 + e->gridH;
}

namespace {
void GridAdvanceCoordsParallel(Sim& sim);
}  // namespace

void GridAdvanceCoords(Sim& sim) {
  MOHO_ZONE("advancecoords: grid");
  if (sim.order == SimOrder::kParallel && sim.entityGrid().ready()) return GridAdvanceCoordsParallel(sim);
  // UpdateCollision runs here only for entities whose transform changed (AdvanceCoords 0x678f10 compares the
  // previous and the new transform, 0x67904b). A unit gets its skirt-wide cells in its constructor (Sim::CreateUnit);
  // one that a script put back on its plain box (RevertCollisionShape: an aircraft that landed, AirUnit.lua) keeps
  // the plain cells until it moves. (Seen: one blast over four parked aircraft; the order it kills them in, and so
  // the order of their explosions' random draws, is the order of their cells.)
  // The units go in the order of the dirty-entity list sim+0xa5c: AdvanceBeat walks it from its oldest link
  // (0x74a239..0x74a25f: [sim+0xa60], then each node's +4) and AdvanceCoords re-registers a unit whose transform
  // changed; in a shared cell the one re-registered later ends up in front (head insertion), which decides who a
  // steering's CheckCollisions asks first. The list keeps its order from beat to beat: an entity is linked when it is
  // made (Entity ctor 0x677c2d), SetPendingTransform 0x678ed9 and AdvanceCoords 0x6790d3 link only an entity that is
  // not on it, and Entity::SetHealth 0x679a3c..0x679a6b moves the entity to the newest end every time (no test). Read in
  // the original (oracle probe mp2_8034, MP2 8029-8034): six units stay linked with the same neighbours through all six
  // beats, the walk is not the motion stage's order (0x100071, 0x10006f, 0x100127, 0x100015, 0x10007b, 0x10005a, against
  // the entity stage's 0x100015, 0x10007b, 0x10005a, 0x100071, 0x10006f, 0x100127), and the Archer 0x10005a, which
  // regenerates (SetHealth each beat), is always the newest link; 0x10007b, hit by a shell at 8031, is newer still in
  // that beat. (Entity::Sync 0x67a0a0 would unlink a unit (+0x1b8 is 0), but no unlink shows in those beats.)
  // Seen: MP2 8031, 0x100127 and 0x10005a both enter cell (49,58); the original re-registers 0x100127 first, so
  // 0x10005a heads the cell, land scout 0x10006f's CheckCollisions of 8033 asks it before 0x100127, puts a record at +0
  // on it and brakes hard at 8034 (case 4). Ours went by the motion stage's order (0x10005a first) and drove on.
  // (Before: MP2 7087, the order by id had 0x10010d before 0x100008 in cell (30,36).)
  // (parallel order: GridAdvanceCoordsParallel below)
  for (Unit* u : sim.DirtyOrder()) {
    if (u->destroyQueued) continue;
    if (u->gridSeen && std::memcmp(&u->gridPos, &u->position, sizeof(Vec3)) == 0 &&
        std::memcmp(&u->gridOri, &u->orientation, sizeof(Quat)) == 0)
      continue;
    GridUpdate(sim, u, true);
  }
  // The third list: shells, shields, script entities, in the dirty-entity list's order as units are (AdvanceBeat's
  // walk 0x74a239..0x74a25f), the order Sim::LinkThird keeps: a shell from its making on, moved to the newest end by
  // each of its steps (Projectile::MotionTick 0x69bf35..0x69bf5b); a shield or script entity linked when made
  // (StandardInit), by its attached turn (SetPendingTransform 0x678ed9, if not linked), by SetHealth / the intel calls,
  // and taken off at every sync (Entity::Sync 0x67a104..0x67a12a: +0x1b8 is 0): one not linked in this beat is not
  // walked (ours: first, by handle; its transform did not change). One whose cells change goes to the head of its
  // cells, so of two that change in one beat the one linked later ends up in front. (Before: by handle. Seen: FAF 3840
  // pro replay 4v4_5 eonnacia 9986, two torpedo-decoy spheres: sim.cpp, the plain entities' turns.)
  std::vector<Entity*>& o = sim.gridScratch;
  o.clear();
  for (Projectile* p : sim.projectiles)
    if (!p->destroyQueued && (p->shape.type != ShapeType::None || p->gridW)) o.push_back(p);
  for (ShieldEntity* s : sim.shields)
    if (!s->destroyQueued && (s->shape.type != ShapeType::None || s->gridW)) o.push_back(s);
  for (Entity* s : sim.scriptEntities)
    if (!s->destroyQueued && s->kind == Entity::Kind::Entity && (s->shape.type != ShapeType::None || s->gridW))
      o.push_back(s);
  const uint32_t now = sim.tick();
  auto key = [now](const Entity* e) -> uint64_t {
    if (e->kind == Entity::Kind::Projectile || e->thirdLinkTick == now) return e->thirdLinkSeq;
    return 0;
  };
  std::sort(o.begin(), o.end(), [&key](const Entity* a, const Entity* b) {
    const uint64_t ka = key(a), kb = key(b);
    return ka != kb ? ka < kb : a->handle < b->handle;
  });
  for (Entity* e : o) GridUpdate(sim, e, false);
}

namespace {
// Parallel order (docs/parallel-mode.md 3.4, steps 5.5 and 5.6): the cells' lists are meant to be canonical (step 2b: by
// creation, whatever order the entities are placed in). They are not always: Sim::CreateUnit places a new unit before
// RegisterEntity gives it its handle, so it goes in as handle 0, at the list's front, and keeps that place until its
// cells change (MOHO64_PAR_GRIDPLACE=verify counts thousands of such cells in the M28x8 game). The order the moved
// entities are placed in can therefore change a list's order; it is fixed here, the order of GridPlaceSerial's list
// (and GridPlacePool keeps it cell by cell). Every unit (the sim's list as it stands, not the dirty order: no
// sort of the units after a health change or a death) and every entity of the third list is looked at on the worker
// pool: whether its transform moved since its cells were taken, and if so its new span (SpanOf: each writes only its
// own gridSeen / gridPos / gridOri); then the moved ones are placed one after another on the sim's thread. (Below
// kParCoordsMin entities, on the sim's thread; with one thread ParallelFor runs the same task once.) With a pool of more
// than one thread (or the order check) and from kParCoordsMin entities, the placing is on the pool too: GridPlacePool.
constexpr size_t kParCoordsMin = 512;

// MOHO64_PAR_GRIDPLACE=0: the moved entities placed one after another on the sim's thread (GridPlaceSerial), as before
// GridPlacePool; else (1, the default) GridPlacePool when the pool has more than one thread or the order check runs.
// =verify, a check that changes nothing of the game: where GridPlacePool would run, both ways run from the same state
// in every beat (GridPlaceVerify) and their grids and entity fields are compared.
enum class GridPlaceMode { kSerial, kPool, kVerify };
GridPlaceMode GridPlaceModeNow() {
  static const GridPlaceMode mode = [] {
    const char* v = std::getenv("MOHO64_PAR_GRIDPLACE");
    if (v && !std::strcmp(v, "0")) return GridPlaceMode::kSerial;
    if (v && !std::strcmp(v, "verify")) return GridPlaceMode::kVerify;
    return GridPlaceMode::kPool;
  }();
  return mode;
}

// GridAdvanceCoordsParallel's work with the placing on the pool too (MOHO64_PAR_GRIDPLACE), the same lists, version
// counts and entity fields:
// 1. Look (on the pool, a task per block of kBlock entities): the units, shells, shields and script entities are taken
//    straight from the sim's four lists, an index running over them in turn, with GridAdvanceCoordsParallel's filters
//    (no list of them is made first). Each entity the old way would place: its span (SpanOf), Place's test and its
//    writes on the entity (EntityGrid::TakeMove: the entity's own span fields), and, if its cells change, a Move in its
//    block's part of `moves` (the block's own slots, from its first) and its index in the block's list of every band
//    of cells its old or new cells may lie in (SpanIndexRange; all bands for a span that wraps the index). The block's
//    tally counts its moves and the versions Place / Remove would count. A task writes its block's entities, its
//    block's slots of moves / bandSlots / bandCount and its tally, nothing else.
// 2. Place (on the pool, a task per band): the cells are split by index into `bands` ranges of bandCells; a band's task
//    takes the moves routed to it in index order (block by block, each block's in its order) and for each takes out its
//    old entries, then puts in its new ones, in the band's cells only (EntityGrid::RemoveMoved, InsertMoved: the cells
//    outside the range are left to their own band's task). No two tasks touch one cell's list.
// 3. The versions: the blocks' tallies summed on the sim's thread (integers).
// Why the result is GridPlaceSerial's: the index order is the order of GridPlaceSerial's list (units, shells, shields,
// script entities, each list in its order, with the same filters), so every cell gets the same changes in the same
// order as from the Place calls one after another; a change of a cell reads only that cell's list and the handles
// (Place's sorted insert), which nothing changes in the stage. The result therefore does not rest on the lists being
// by handle: they are not always (Sim::CreateUnit places a new unit before RegisterEntity gives it its handle, so it
// goes in as handle 0, at the front, and stays there until its cells change). The version counts are sums. An entity
// is in at most one of the four lists (a shield is in `shields` and `scriptEntities`, but the latter's filter keeps
// only plain entities), so each is looked at once, as before.
void GridPlacePool(Sim& sim) {
  EntityGrid& g = sim.entityGrid();
  WorkerPool& pool = sim.workers();
  const std::vector<Unit*>& units = sim.units();
  const std::vector<Projectile*>& projs = sim.projectiles;
  const std::vector<ShieldEntity*>& shields = sim.shields;
  const std::vector<Entity*>& ents = sim.scriptEntities;
  const size_t nU = units.size(), nP = projs.size(), nS = shields.size();
  const size_t n = nU + nP + nS + ents.size();
  constexpr size_t kBlock = 256;
  const size_t blocks = (n + kBlock - 1) / kBlock;
  const size_t cells = g.CellCount();
  // (4 bands a thread: the place stage's wall 0.45 / 0.40 / 0.33 / 0.32 s at 1 / 2 / 4 / 8 a thread, M28x8 15,000 beats
  // at 4 threads; more bands balance the battles' crowded cells better)
  const size_t bands = std::max<size_t>(1, std::min<size_t>({32, 4 * static_cast<size_t>(pool.Threads()), cells}));
  const size_t bandCells = (cells + bands - 1) / bands;
  struct Tally {
    uint32_t moves = 0;
    uint32_t versions[3] = {0, 0, 0};
  };
  // (the sim's thread's lists; a worker reaches them through these references)
  static thread_local simheap::Kept<std::vector<EntityGrid::Move>> movesKept;
  static thread_local simheap::Kept<std::vector<Tally>> tallyKept;
  static thread_local simheap::Kept<std::vector<uint32_t>> bandSlotsKept;  // [block][band][kBlock]: indices into moves
  static thread_local simheap::Kept<std::vector<uint32_t>> bandCountKept;  // [block][band]
  std::vector<EntityGrid::Move>& moves = movesKept.Get();
  std::vector<Tally>& tally = tallyKept.Get();
  std::vector<uint32_t>& bandSlots = bandSlotsKept.Get();
  std::vector<uint32_t>& bandCount = bandCountKept.Get();
  if (moves.size() < n) moves.resize(n);
  if (tally.size() < blocks) tally.resize(blocks);
  if (bandSlots.size() < blocks * bands * kBlock) bandSlots.resize(blocks * bands * kBlock);
  if (bandCount.size() < blocks * bands) bandCount.resize(blocks * bands);
  auto look = [&](size_t b0, size_t b1, int) {
    for (size_t blk = b0; blk < b1; ++blk) {
      const size_t i0 = blk * kBlock, i1 = std::min(n, i0 + kBlock);
      Tally& t = tally[blk];
      t = Tally{};
      uint32_t* count = &bandCount[blk * bands];
      std::fill(count, count + bands, 0u);
      uint32_t* slots = &bandSlots[blk * bands * kBlock];
      for (size_t i = i0; i < i1; ++i) {
        Entity* x;
        bool widened = false;
        if (i < nU) {
          Unit* u = units[i];
          if (u->destroyQueued) continue;
          // (a unit that did not move keeps its cells: GridAdvanceCoordsParallel's test)
          if (u->gridSeen && std::memcmp(&u->gridPos, &u->position, sizeof(Vec3)) == 0 &&
              std::memcmp(&u->gridOri, &u->orientation, sizeof(Quat)) == 0)
            continue;
          x = u;
          widened = true;
        } else {
          const size_t j = i - nU;
          if (j < nP) {
            x = projs[j];
          } else if (j - nP < nS) {
            x = shields[j - nP];
          } else {
            x = ents[j - nP - nS];
            if (x->kind != Entity::Kind::Entity) continue;
          }
          if (x->destroyQueued || (x->shape.type == ShapeType::None && !x->gridW)) continue;
        }
        const GridSpan s = SpanOf(x, widened);
        const size_t mi = i0 + t.moves;
        EntityGrid::Move& m = moves[mi];
        if (!g.TakeMove(x, s.x0, s.z0, s.w, s.h, &m)) continue;
        ++t.moves;
        t.versions[m.k] += m.ow ? 2u : 1u;  // (Place's count, and Remove's when it had cells)
        // the bands its old and its new cells may lie in: [lo[q], hi[q]], q = 0 old, 1 new
        size_t lo[2] = {1, 1}, hi[2] = {0, 0};  // (empty)
        auto range = [&](int q, int x0, int z0, int w, int h) {
          if (!w || !h) return;
          uint32_t f, l;
          if (g.SpanIndexRange(x0, z0, w, h, &f, &l)) {
            lo[q] = f / bandCells;
            hi[q] = l / bandCells;
          } else {
            lo[q] = 0;
            hi[q] = bands - 1;
          }
        };
        range(0, m.ox0, m.oz0, m.ow, m.oh);
        range(1, m.nx0, m.nz0, m.nw, m.nh);
        for (size_t b = lo[0]; b <= hi[0]; ++b) slots[b * kBlock + count[b]++] = static_cast<uint32_t>(mi);
        for (size_t b = lo[1]; b <= hi[1]; ++b)
          if (b < lo[0] || b > hi[0]) slots[b * kBlock + count[b]++] = static_cast<uint32_t>(mi);
      }
    }
  };
  pool.ParallelFor("advancecoords: grid spans", blocks, 1, look);
  MOHO_ZONE_N(zPlace, "advancecoords: grid place");
  auto place = [&](size_t b0, size_t b1, int) {
    for (size_t b = b0; b < b1; ++b) {
      const size_t lo = b * bandCells, hi = std::min(cells, lo + bandCells);
      for (size_t blk = 0; blk < blocks; ++blk) {
        const uint32_t* slots = &bandSlots[(blk * bands + b) * kBlock];
        for (uint32_t j = 0, c = bandCount[blk * bands + b]; j < c; ++j) {
          const EntityGrid::Move& m = moves[slots[j]];
          g.RemoveMoved(m, lo, hi);  // (Place: Remove, then its loop)
          g.InsertMoved(m, lo, hi);
        }
      }
    }
  };
  pool.ParallelFor("advancecoords: grid place", bands, 1, place);
  uint64_t versions[3] = {0, 0, 0};
  for (size_t blk = 0; blk < blocks; ++blk)
    for (int k = 0; k < 3; ++k) versions[k] += tally[blk].versions[k];
  for (int k = 0; k < 3; ++k)
    if (versions[k]) g.AddVersions(k, versions[k]);
}

void GridPlaceSerial(Sim& sim);
void GridPlaceVerify(Sim& sim);

void GridAdvanceCoordsParallel(Sim& sim) {
  const GridPlaceMode mode = GridPlaceModeNow();
  if (mode != GridPlaceMode::kSerial) {
    const WorkerPool& pool = sim.workers();
    const bool check = pool.Check().mode != ParCheck::kOff;
    const size_t n = sim.units().size() + sim.projectiles.size() + sim.shields.size() + sim.scriptEntities.size();
    if (check || (pool.Threads() > 1 && n >= kParCoordsMin))
      return mode == GridPlaceMode::kVerify ? GridPlaceVerify(sim) : GridPlacePool(sim);
  }
  GridPlaceSerial(sim);
}

// MOHO64_PAR_GRIDPLACE=verify: GridPlaceSerial and GridPlacePool from the same state, compared: every cell's lists and
// the version counts (EntityGrid::SameAs), and every entity's grid fields (its span, gridSeen, gridPos, gridOri). When
// they differ an error line says at which beat, and the beat goes on with the serial way's result. A check only
// (copies of the whole grid every beat: slow).
void GridPlaceVerify(Sim& sim) {
  struct Fields {
    Entity* e;
    uint16_t x0, z0, w, h;
    bool seen;
    Vec3 pos;
    Quat ori;
  };
  auto take = [&sim](std::vector<Fields>* out) {
    out->clear();
    auto add = [out](Entity* e) { out->push_back({e, e->gridX0, e->gridZ0, e->gridW, e->gridH, e->gridSeen, e->gridPos, e->gridOri}); };
    for (Unit* u : sim.units()) add(u);
    for (Projectile* p : sim.projectiles) add(p);
    for (ShieldEntity* s : sim.shields) add(s);
    for (Entity* s : sim.scriptEntities) add(s);
  };
  auto put = [](const std::vector<Fields>& in) {
    for (const Fields& f : in) {
      Entity* e = f.e;
      e->gridX0 = f.x0, e->gridZ0 = f.z0, e->gridW = f.w, e->gridH = f.h;
      e->gridSeen = f.seen, e->gridPos = f.pos, e->gridOri = f.ori;
    }
  };
  auto same = [](const std::vector<Fields>& a, const std::vector<Fields>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
      const Fields &x = a[i], &y = b[i];
      if (x.e != y.e || x.x0 != y.x0 || x.z0 != y.z0 || x.w != y.w || x.h != y.h || x.seen != y.seen ||
          std::memcmp(&x.pos, &y.pos, sizeof(Vec3)) != 0 || std::memcmp(&x.ori, &y.ori, sizeof(Quat)) != 0)
        return false;
    }
    return true;
  };
  EntityGrid& g = sim.entityGrid();
  std::vector<Fields> before, serialFields, poolFields;
  take(&before);
  const EntityGrid start = g;
  GridPlaceSerial(sim);
  const EntityGrid serial = g;
  take(&serialFields);
  g = start;
  put(before);
  GridPlacePool(sim);
  take(&poolFields);
  const bool gridSame = g.SameAs(serial), fieldsSame = same(serialFields, poolFields);
  static std::atomic<uint64_t> beats{0}, differ{0}, moved{0};
  const uint64_t b = ++beats;
  for (size_t i = 0; i < before.size(); ++i)  // (how many entities changed cells: that the check had work to see)
    if (before[i].x0 != serialFields[i].x0 || before[i].z0 != serialFields[i].z0 || before[i].w != serialFields[i].w ||
        before[i].h != serialFields[i].h)
      ++moved;
  if (!gridSame || !fieldsSame) {
    const uint64_t d = ++differ;
    if (d <= 20)
      Logf(LogLevel::Error, "gridplace verify: tick %u: the pool's placing differs from the serial one:%s%s", sim.tick(),
           gridSame ? "" : " the grid's lists or versions", fieldsSame ? "" : " the entities' grid fields");
    g = serial;
    put(serialFields);
  }
  if (b % 500 == 0)
    Logf(LogLevel::Info, "gridplace verify: %llu beats compared, %llu differ; %llu cell changes seen; cells not by handle now %zu",
         static_cast<unsigned long long>(b), static_cast<unsigned long long>(differ.load()),
         static_cast<unsigned long long>(moved.load()), g.UnsortedCells());
}

void GridPlaceSerial(Sim& sim) {
  std::vector<std::pair<Entity*, bool>>& all = sim.gridMoved;
  all.clear();
  for (Unit* u : sim.units())
    if (!u->destroyQueued) all.emplace_back(u, true);
  for (Projectile* p : sim.projectiles)
    if (!p->destroyQueued && (p->shape.type != ShapeType::None || p->gridW)) all.emplace_back(p, false);
  for (ShieldEntity* s : sim.shields)
    if (!s->destroyQueued && (s->shape.type != ShapeType::None || s->gridW)) all.emplace_back(s, false);
  for (Entity* s : sim.scriptEntities)
    if (!s->destroyQueued && s->kind == Entity::Kind::Entity && (s->shape.type != ShapeType::None || s->gridW))
      all.emplace_back(s, false);
  // (the sim's thread's list; a worker reaches it through this reference: a thread_local named in the task would be
  // the worker's own)
  static thread_local simheap::Kept<std::vector<GridSpan>> spanListKept;
  std::vector<GridSpan>& spanList = spanListKept.Get();
  static thread_local simheap::Kept<std::vector<uint8_t>> movedListKept;
  std::vector<uint8_t>& movedList = movedListKept.Get();
  std::vector<GridSpan>& spans = spanList;
  std::vector<uint8_t>& moved = movedList;
  spans.resize(all.size());
  moved.assign(all.size(), 0);
  auto look = [&](size_t b, size_t e, int) {
    for (size_t k = b; k < e; ++k) {
      Entity* x = all[k].first;
      // (a unit that did not move keeps its cells, as the original's AdvanceCoords: GridAdvanceCoords above; the
      // third list's entities are always looked at, and Place keeps an unchanged span)
      if (all[k].second && x->gridSeen && std::memcmp(&x->gridPos, &x->position, sizeof(Vec3)) == 0 &&
          std::memcmp(&x->gridOri, &x->orientation, sizeof(Quat)) == 0)
        continue;
      moved[k] = 1;
      spans[k] = SpanOf(x, all[k].second);
    }
  };
  if (all.size() >= kParCoordsMin || sim.workers().Check().mode != ParCheck::kOff)
    sim.workers().ParallelFor("advancecoords: grid spans", all.size(), 256, look);
  else
    look(0, all.size(), 0);
  MOHO_ZONE_N(zPlace, "advancecoords: grid place");
  EntityGrid& g = sim.entityGrid();
  for (size_t k = 0; k < all.size(); ++k)
    if (moved[k]) g.Place(all[k].first, spans[k].x0, spans[k].z0, spans[k].w, spans[k].h);
}
}  // namespace

}  // namespace moho
