// The entity grid (the o-grid's entity hash, engine-ref rect_queries.md): 4x4-world-unit cells, each
// with a list of units and a list of props. An entity is registered in every cell its collision AABB
// touches (a unit's box widened to its skirt); it is re-registered, at the head of each cell's list,
// only when that cell span changes. GetUnitsInRect / GetReclaimablesInRect return everything
// registered in the cells a rect touches, in grid order (rows by z, columns by x, units before props,
// the most recently registered first).
#pragma once
#include <cstdint>
#include <vector>

namespace moho {

class Sim;
class Entity;

class EntityGrid {
 public:
  // cells: the map's size in world units / 4 (heightfield vertices - 1, >> 2)
  void Init(int mapW, int mapH);
  // Set an entity's cell span; re-registers only if it changed (w or h 0: in no cell).
  void Place(Entity* e, int cx0, int cz0, int w, int h);
  void Remove(Entity* e);
  // Everything registered in the cells the rect touches (mask 1: units, 2: props), each once, in grid
  // order (Rect2fToInt16 + GatherUnmarked).
  void Gather(float x0, float z0, float x1, float z1, int mask, std::vector<Entity*>* out);
  // COGrid::CollectEntitiesInBox's cell span (func_AABoxToRect 0x4fcbe0: floor / ceil, like an entity's own span).
  // Here the mask also has 4: shells (0x400) and 8: the rest of the third list (0x800), which a cell gives after
  // its units and props (0x4fd000).
  void GatherBox(float x0, float z0, float x1, float z1, int mask, std::vector<Entity*>* out);
  // The units of GatherBox's cells (mask 1), each once, without the marks GatherBox writes, so that the parallel path
  // searches may ask it at the same time: a list entry counts only in the first cell where the unit's own span meets the
  // rect's cells. The order is not GatherBox's (for callers that ask whether any of them passes a test).
  void GatherUnitsBox(float x0, float z0, float x1, float z1, std::vector<Entity*>* out) const;
  // The cells a segment passes, from its start to its end, and in each cell the third list (shells, shields,
  // script entities: what has a collision primitive and is no unit and no prop) and then the units; props are not
  // asked. Each entity once, where it is first met. (COGrid's line query 0x4fd200, behind
  // GetEntityCollisionsInLine 0x7229c0: a shell's and a beam's candidates, in the order they are asked.)
  void GatherLine(float fromX, float fromZ, float toX, float toZ, std::vector<Entity*>* out);
  // GatherBox's result, the same entities in the same order, without the marks it writes (each entity once, where it
  // is first met, through a table of this thread's own): what a speculative task may ask while others read the grid
  // (core/speculate.h). Writes nothing of the grid or of an entity.
  void GatherBoxNoMarks(float x0, float z0, float x1, float z1, int mask, std::vector<Entity*>* out) const;
  // GatherBox's order without the gather, for a caller that already holds the units it wants and needs them as
  // GatherBox (mask 1) would have given them: BoxCells is the box's cell rect (GatherBox's own), and BoxOrderKey says
  // whether GatherBox would find the unit there and gives its place in the result: the first of the rect's cells, row
  // by row, in whose list the unit stands (the high half) and how far from that list's head (the low half). Sorting by
  // the key is GatherBox's order. Reads only; costs the unit's own cells instead of every cell of the box.
  struct Box {
    int cx0 = 0, cz0 = 0, cols = 0, rows = 0;
  };
  Box BoxCells(float x0, float z0, float x1, float z1) const;
  bool BoxOrderKey(const Entity* e, const Box& b, uint64_t* key) const;
  bool ready() const { return w_ > 0; }
  // Parallel order (docs/parallel-mode.md 3.4): a cell's lists kept in creation order (by Entity::handle) instead of
  // the original's "the last registered at the head", so that what every query finds, and in what order, does not
  // depend on the order the entities were placed in. Set by the Sim at the grid's creation and in Start; turning it on
  // sorts what the lists already hold.
  void SetCanonical(bool c);
  // With the engine's fixes: a shape wider than two maps (a script's; from about 260,000 units on it is billions of cells
  // and the game stands still) is entered over two maps' width at most. Every cell under the shape has it all the same;
  // what goes missing is the overrun of a wide, thin one into rows it does not touch (Cell's wrap). Not in replays.
  void SetCapped(bool c) { capped_ = c; }
  // Place split for the worker pool (parallel order's AdvanceCoords, GridAdvanceCoordsParallel: MOHO64_PAR_GRIDPLACE).
  // TakeMove is Place's test and its writes on the entity: false when Place would change nothing; else the entity's
  // old and new spans go into m and its span fields are set as Place sets them. It writes that entity and m only and
  // reads only the grid's size: the task that owns the entity calls it. RemoveMoved then InsertMoved make a move's
  // changes to the lists in the cells [lo, hi) only, exactly as Place's Remove and its loop would (the old cells'
  // entries taken out, the new cells' put in, cell by cell in Place's order), so that tasks given cell ranges apart
  // touch no list in common. A task that takes its moves in the order Place would have been called in gives every cell
  // of its range the same sequence of changes as the calls one after another, so the same list (a cell's change reads
  // that cell's list and the entities' handles only). AddVersions counts what the moves' Remove and Place would have
  // counted (Place 1, Remove 1 if it had cells).
  struct Move {
    Entity* e;
    uint16_t ox0, oz0, ow, oh;  // the cells it was registered in (ow 0: none)
    uint16_t nx0, nz0, nw, nh;  // its new cells (nw 0: none)
    uint8_t k;                  // its list
  };
  bool TakeMove(Entity* e, int cx0, int cz0, int w, int h, Move* m) const;
  // The cell indices a span is registered at (Cell over the span) lie in [*first, *last]; false when the span wraps
  // the index (then any cell may be one of them).
  bool SpanIndexRange(int x0, int z0, int w, int h, uint32_t* first, uint32_t* last) const;
  void RemoveMoved(const Move& m, size_t lo, size_t hi);
  void InsertMoved(const Move& m, size_t lo, size_t hi);
  void AddVersions(int k, uint64_t n) { version_[k] += n; }
  size_t CellCount() const { return lists_[0].size(); }
  // Every cell's lists, the version counts and the layout the same as o's (MOHO64_PAR_GRIDPLACE=verify's compare)
  bool SameAs(const EntityGrid& o) const;
  // In canonical order: how many cells' lists are not by handle (MOHO64_PAR_GRIDPLACE=verify's note)
  size_t UnsortedCells() const;
  // Counts every change of the cells' lists of kind k (0 units, 1 props, 2 the rest; Place, Remove, Init): a
  // speculative task notes it as a read, so that a list changed after the task ran (a unit made, a shape set from Lua,
  // a falling tree in the stage) throws its result away.
  const uint64_t& version(int k) const { return version_[k]; }

 private:
  int w_ = 0, h_ = 0;
  bool capped_ = false;
  // EntityOccupationManager 0x4fcd20: shift = bsr(W) (+0xc), mask = W * H - 1 (+8). A cell's list is at
  // ((z << shift) + x) & mask, and an entity's own cells (CollisionShape::Add 0x4fd420 / Remove 0x4fd490) and the line
  // march (0x4fd200) take that index for any cell, the map's or not: a cell east of the last column is a cell of the
  // next row, one south of the last row one of the first. Only the rect queries (0x4fd000) clip to W and H.
  int shift_ = 0;
  uint32_t mask_ = 0;
  size_t Cell(int x, int z) const {
    return static_cast<size_t>(((static_cast<uint32_t>(z) << shift_) + static_cast<uint32_t>(x)) & mask_);
  }
  // per cell; the back is the head. 0: units (0x100), 1: props (0x200), 2: shells (0x400) and shields, beams,
  // script entities (0x800)
  std::vector<std::vector<Entity*>> lists_[3];
  uint64_t version_[3] = {0, 0, 0};
  bool canonical_ = false;
};

// Entity::UpdateCollision / UpdateRect: the entity's cell span from its collision primitive (none: no
// cell). widened: a unit's box half-extents in X and Z become half max(Size, |SkirtOffset| + SkirtSize)
// (Unit::UpdateCollision, also in the Unit constructor); else the plain primitive (shape changes from Lua).
void GridUpdate(Sim& sim, Entity* e, bool widened);
void GridRemove(Sim& sim, Entity* e);
// Step 13 of the beat (Entity::AdvanceCoords): every unit's widened span, and the span of everything in the third
// list, in the order they were made (the order their turns set their transforms in).
void GridAdvanceCoords(Sim& sim);
// Whether a grid query of the box [mn, mx] finds the entity: the cells it is registered in (its span as the grid
// has it: skirt-wide for a unit unless a script set its shape since it last moved, as of the last AdvanceCoords)
// against the box's cells (func_AABoxToRect 0x4fcbe0). GatherUnmarkedUnitsInBox 0x721c00 and CollectEntitiesInBox
// 0x721dc0 see only these before any box is compared.
bool GridFindsInBox(Sim& sim, const Entity* e, float x0, float z0, float x1, float z1);

}  // namespace moho
