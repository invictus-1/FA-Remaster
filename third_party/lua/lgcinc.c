/*
** moho64: the collector's mode, and the incremental collector.
** Copyright (C) 1994-2003 Tecgraf, PUC-Rio (Lua 5.0; MIT licence, see lua.h); the moho64 changes are under the
** same licence.
**
** A Lua state runs one of two collectors, chosen once, right after lua_open:
** - classic: Lua 5.0's stop-the-world mark and sweep (lgc.c), unchanged; the default;
** - incremental (this file): a tri-colour collector after the DESIGN of Lua 5.1's (by R. Ierusalimschy, L. H. de
**   Figueiredo, W. Celes; MIT licence): two whites, so that a sweep can stop part-way; gray lists; write barriers
**   (lgc.h); an atomic step that re-marks the roots, the threads and the tables written since they were traversed,
**   and clears the weak tables. What is NOT 5.1's: it is written for 5.0's objects (lgc.c's traversals and weak
**   clearing, kept as they are); it is stepped only at the end of a beat (lua_gpg_gcstep), never in the middle of a
**   script except in an emergency; and its budget and trigger count OBJECTS, never bytes or time, so that every
**   machine and platform collects at the same moments (gc_design.md).
**   From Lua 5.2's DESIGN (same authors and licence): tables written since their traversal are traversed again
**   before the atomic step, not only at it (regraytables). Ours, not Lua's: weak tables are listed in an array
**   (weakv) and are otherwise tables like any other (black, barriers), so that the atomic step only checks their mode
**   and clears them; and finalisers (__gc) are not run (the sim's scripts have none; the sweep reports one).
**
** The colours (the `marked' byte, incremental states only):
**   bit 0 / bit 1   white 0 / white 1 (the current white is the one new objects get; the other one, after an
**                   atomic step, means dead)
**   bit 2           black (traversed; neither white bit)
**   neither         gray (on a gray list)
**   bit 3           tables: weak keys; udata: finalized
**   bit 4           tables: weak values
**   bit 5           fixed (never collected: reserved words, metamethod names, the memory error message)
**   bit 6           tables: in this cycle's weak array
*/

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 199309L  /* clock_gettime and struct timespec under -std=c99 (nowus below) */
#endif

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define lgcinc_c

#include "lua.h"

#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lmem.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
#include "ltm.h"

/* (saved games, lmem.c: the collector's own lists lie where the state does) */
#define malloc(n)	luaM_outrealloc(NULL, n)
#define calloc(n, s)	luaM_outcalloc(n, s)
#define realloc(p, n)	luaM_outrealloc(p, n)
#define free(p)	luaM_outfree(p)


#define WHITE0		(1<<0)
#define WHITE1		(1<<1)
#define WHITES		(WHITE0 | WHITE1)
#define BLACK		(1<<2)
#define KEYWEAK		(1<<3)
#define FINALIZED	(1<<3)
#define VALUEWEAK	(1<<4)
#define FIXED		(1<<5)
#define WEAKLISTED	(1<<6)  /* tables: in this cycle's weak array (cleared by the sweep) */
#define CLASSICFIX	(1<<4)  /* lstring.h luaS_fix in a classic state */
#define LOGGED		(1<<7)  /* tables: its stores since its traversal are logged (written slots, lgc.h luaC_logslot) */

enum { GCSpause, GCSpropagate, GCSsweepstring, GCSsweep };

typedef struct GCInc {
  lu_byte state;
  lu_byte currentwhite;
  int sweepstr;           /* the next string bucket to sweep */
  GCObject **sweepgc;     /* where the sweep of rootgc stands */
  GCObject **sweepud;     /* ... and of rootudata */
  GCObject *gray;         /* gray tables, closures, threads and protos to traverse */
  GCObject *grayagain;    /* threads, and black tables written since (re-traversed at the atomic step): those put
                          ** there since regraytables last ran; the threads it left are in `waiting' */
  /* the threads regraytables left on grayagain, in the list's order (a deque: `wrev' 0 = waiting[wlo..whi) is the
  ** list's order, 1 = the reverse); outside Lua's byte count, as weakv */
  GCObject **waiting;
  size_t wlo, whi, wcap;
  int wrev;
  int verifyorder;        /* MOHO64_GC_VERIFYORDER: the old list kept beside, compared at the atomic step */
  GCObject **vlist;       /* (verify: the old grayagain list, head first) */
  size_t vn, vcap;
  unsigned long vchecks, ventries;  /* (verify: atomic steps checked, entries compared) */
  /* the written slots (option 2): per logged table its log, an open-addressing map by address (outside Lua's count) */
  struct WLog *wl;
  size_t wlcap, wln;
  int logon;              /* MOHO64_GC_WRITTENSLOTS=0: off (every re-traversal scans in full, as before) */
  int verifylog, logstats;  /* MOHO64_GC_VERIFYLOG, MOHO64_GC_LOGSTATS */
  lu_mem logscans, logslots, logskipped, logfull, vlogchecks, vlogchildren, wlleft, wlstale;
  GCObject **weakv;       /* the weak tables traversed in this cycle, once each (cleared at the atomic step); an
                          ** array, so that a weak table's gclist serves the gray lists as any table's does */
  size_t nweak, capweak;
  lu_mem nobjects;        /* collectable objects in the heap, garbage included (strings and open upvalues too) */
  lu_mem made;            /* objects made since the last step */
  lu_mem estimate;        /* objects alive at the last atomic step (those then counted, less those its sweep freed) */
  lu_mem prevestimate;    /* ... and at the one before (the `hard' limit counts from the larger) */
  lu_mem atatomic, freed; /* the count at the atomic step; what the sweep has freed since */
  lu_mem debt;            /* units a capped step left over */
  int pause, stepmul, minstep, maxstep, hard;  /* the tuning (gc_design.md 4); MOHO64_GC_* at the switch */
  lu_mem ceiling;         /* the emergency's absolute object count */
  int finishnow;          /* finish the cycle at the next step (collectgarbage, MOHO64_GC_DUE) */
  int loading;            /* no beat has run yet: while the scripts load, a full cycle each time the objects double */
  lu_mem rebacks;         /* tables a barrier turned gray again in this cycle (statistics) */
  int verify;             /* MOHO64_GC_VERIFY: check at every atomic step that nothing reachable is white */
  /* statistics (lua_gpg_gcstats) */
  lu_mem cycles, lastunits, maxunits, lastatomic, maxatomic, verifyfails, gcobjects;
  lu_mem lastregray, maxregray, lastrebacks, maxrebacks;  /* the atomic step's grayagain part: units, tables */
  int phases;             /* MOHO64_GC_PHASES: time and slots of each part of the atomic step, on stderr (statistics) */
  lu_mem visits;          /* table and stack slots looked at (statistics, MOHO64_GC_PHASES) */
  /* the host's worker pool for the atomic step's weak tables (lua_gpg_setparfor; NULL: all on this thread) */
  lua_GpgParFor parfor;
  void *parhost;
  size_t parmin;          /* the weak tables in a cycle from which the pool is used */
  global_State *g;        /* (for the pool's tasks) */
  lu_byte *wres;          /* per weak table: the mode the pool's check read, and whether its metatable's "no __mode"
                          ** cache bit is to be set (as long as weakv) */
  size_t capres;
} GCInc;

#define G_(L)		G(L)
#define INC(L)		(G(L)->inc)
#define otherwhite(g)	((g)->inc->currentwhite ^ WHITES)
#define iswhite(o)	((o)->gch.marked & WHITES)
#define isblack(o)	((o)->gch.marked & BLACK)
#define isdead(g,o)	(((o)->gch.marked & otherwhite(g) & WHITES) && !((o)->gch.marked & FIXED))
#define white2gray(o)	((o)->gch.marked &= cast(lu_byte, ~WHITES))
#define gray2black(o)	((o)->gch.marked |= BLACK)
#define black2gray(o)	((o)->gch.marked &= cast(lu_byte, ~BLACK))
#define makewhite(g,o) \
  ((o)->gch.marked = cast(lu_byte, ((o)->gch.marked & ~(WHITES | BLACK)) | (g)->inc->currentwhite))


/* ---- marking ---- */

static void reallymark (global_State *g, GCObject *o);
static void vpush (GCInc *inc, GCObject *o);  /* (option 1's verify) */

#define markobj(g,o)	{ if (iscollectable(o) && iswhite(gcvalue(o))) reallymark(g, gcvalue(o)); }
#define markgco(g,o)	{ if ((o) != NULL && iswhite(valtogco(o))) reallymark(g, valtogco(o)); }

static void reallymark (global_State *g, GCObject *o) {
  GCInc *inc = g->inc;
  white2gray(o);
  switch (o->gch.tt) {
    case LUA_TSTRING: gray2black(o); break;
    case LUA_TUSERDATA: {
      gray2black(o);
      markgco(g, gcotou(o)->uv.metatable);
      break;
    }
    case LUA_TUPVAL: {  /* a closed upvalue (an open one is not in the heap's lists and keeps its colour) */
      UpVal *uv = gcotouv(o);
      gray2black(o);
      markobj(g, uv->v);
      break;
    }
    case LUA_TFUNCTION: gcotocl(o)->c.gclist = inc->gray; inc->gray = o; break;
    case LUA_TTABLE: gcotoh(o)->gclist = inc->gray; inc->gray = o; break;
    case LUA_TTHREAD: gcototh(o)->gclist = inc->gray; inc->gray = o; break;
    case LUA_TPROTO: gcotop(o)->gclist = inc->gray; inc->gray = o; break;
    default: lua_assert(0);
  }
}

static void weakpush (GCInc *inc, GCObject *o) {
  if (inc->nweak == inc->capweak) {
    size_t cap = inc->capweak ? inc->capweak * 2 : 1024;
    GCObject **v = (GCObject **)luaM_nearrealloc(inc, inc->weakv, cap * sizeof(GCObject *));  /* (outside Lua's byte count) */
    if (v == NULL) { fprintf(stderr, "moho64 gc: out of memory for the weak tables\n"); abort(); }
    inc->weakv = v;
    inc->capweak = cap;
  }
  inc->weakv[inc->nweak++] = o;
}


/* ---- written slots (option 2, e1e 2026-11-07) ----
** A table written while it is black (marking) goes back on grayagain (luaC_incbarriert) and was traversed again in
** full: M28's big zone and map tables, written every beat, were re-scanned every beat of a cycle's marking (variant
** B1 12000 beats: 1.6 G slots, ~85% of the marking, for ~9 M stores). After a traversal every child of the table is
** marked (not white) until the cycle's flip, so its white children can only be in slots written since; the stores
** are logged here (slot numbers, from luaC_logslot), and the re-traversal looks at those slots only, in the full
** scan's order (the array part from the top, then the hash part from the top), the same per-slot rules. It is charged
** for the slots it looks at. (Until 2026-12-07 it was charged as a full scan: in a long game of eight M28 the tables
** written every beat then used up every beat's budget, a cycle's marking took thousands of beats, and the garbage
** grew to 33 M objects with 1.3 M alive.) Logged only while marking, from the first store into the
** black table on (its barrier). Not logged, so scanned in full as before: a table whose slots moved (resize) or
** whose log grew past a quarter of its slots; a table whose weak mode is no longer the one its last traversal had.
** The log is C memory (outside Lua's byte count), keyed by the table's address, and is dropped at the re-traversal,
** which always comes in the same cycle (grayagain, at the latest at the atomic step).
** Weak tables too (2026-12-05): a weak traversal marks less per slot (no keys of a weak-keyed table, no values of a
** weak-valued one), and what it did mark stays marked until the flip like any other child, so the log's scan with
** the same per-slot rules gives the full scan's marks in its order. Why it matters: Lua 5.0's `sizes' table
** (lauxlib.c getsizes: every table table.insert / table.remove / table.setn ever touched, weak keys, numbers as
** values) is written every beat by a script AI and was re-scanned in full every beat of a cycle's marking. Chris's
** 40-minute game of 2026-12-04 (nine M28 armies): that one table, 2,097,152 slots, 12,132 full scans, 11.4 G of the
** 11.6 G slots all re-traversals looked at, 88% of the collector's time; with the log 4 full scans, the same units,
** calls, sweeps and game. */
typedef struct WLog {
  Table *t;
  int *idx;  /* >= 0: array slot; < 0: hash node -(j + 1) */
  unsigned int n, cap;
  int asize, lsize;
  Node *node;
  TObject *array;
  int full;
  lu_byte mode;  /* KEYWEAK | VALUEWEAK as the table's last traversal had them (the log's scan marks by the same) */
} WLog;

static size_t wl_hash (GCInc *inc, Table *t) {
  return (size_t)(((unsigned long long)(size_t)t >> 4) * 0x9E3779B97F4A7C15ull >> 20) & (inc->wlcap - 1);
}

static WLog *wl_find (GCInc *inc, Table *t) {
  size_t i;
  if (inc->wlcap == 0) return NULL;
  for (i = wl_hash(inc, t); inc->wl[i].t; i = (i + 1) & (inc->wlcap - 1))
    if (inc->wl[i].t == t) return &inc->wl[i];
  return NULL;
}

static WLog *wl_insert (GCInc *inc, Table *t) {
  size_t i;
  if (2 * (inc->wln + 1) > inc->wlcap) {  /* grow (load at most 1/2) */
    size_t k, oldcap = inc->wlcap, cap = oldcap ? oldcap * 2 : 256;
    WLog *old = inc->wl;
    inc->wl = (WLog *)luaM_nearrealloc(inc, NULL, cap * sizeof(WLog));
    if (inc->wl == NULL) { fprintf(stderr, "moho64 gc: out of memory for the written slots\n"); abort(); }
    memset(inc->wl, 0, cap * sizeof(WLog));
    inc->wlcap = cap;
    for (k = 0; k < oldcap; k++)
      if (old[k].t) {
        for (i = wl_hash(inc, old[k].t); inc->wl[i].t; i = (i + 1) & (cap - 1)) {}
        inc->wl[i] = old[k];
      }
    free(old);
  }
  for (i = wl_hash(inc, t); inc->wl[i].t; i = (i + 1) & (inc->wlcap - 1)) {}
  memset(&inc->wl[i], 0, sizeof(WLog));
  inc->wl[i].t = t;
  inc->wln++;
  return &inc->wl[i];
}

static void wl_remove (GCInc *inc, WLog *e) {  /* (linear probing: the backward shift) */
  size_t i = (size_t)(e - inc->wl), j = i, m = inc->wlcap - 1;
  free(e->idx);
  for (;;) {
    size_t k;
    inc->wl[i].t = NULL;
    for (;;) {
      j = (j + 1) & m;
      if (inc->wl[j].t == NULL) { inc->wln--; return; }
      k = wl_hash(inc, inc->wl[j].t);
      if ((i <= j) ? (i < k && k <= j) : (i < k || k <= j)) continue;  /* (k is cyclically in (i, j]: stays) */
      break;
    }
    inc->wl[i] = inc->wl[j];
    i = j;
  }
}

/* The logs left when the marking ends (the atomic step, before the flip): a store logged into a black table that did
** not happen after all (luaV_settable: an existing key with a nil value and a __newindex, which then runs instead)
** leaves the table black, LOGGED and off grayagain, so never re-traversed: its log is dropped here, while the table
** is certainly alive (black: it survives this cycle's sweep), never later (a table freed by a later sweep would be
** written through a stale key). Dropping changes no mark: nothing was stored. */
static void wl_clear (GCInc *inc) {
  size_t k;
  for (k = 0; k < inc->wlcap; k++)
    if (inc->wl[k].t) {
      inc->wl[k].t->marked &= cast(lu_byte, ~LOGGED);
      free(inc->wl[k].idx);
      inc->wl[k].t = NULL;
      inc->wlleft++;
    }
  inc->wln = 0;
}

void luaC_inclogslot (lua_State *L, struct Table *t, const TObject *slot) {
  GCInc *inc = G(L)->inc;
  WLog *e;
  int x;
  if (inc == NULL || inc->state != GCSpropagate || !inc->logon) return;
  if (t->marked & LOGGED) {
    e = wl_find(inc, t);
    if (e == NULL || e->full) return;
  }
  else if (isblack(valtogco(t))) {  /* the first store since its traversal (its barrier follows) */
    e = wl_insert(inc, t);
    e->mode = cast(lu_byte, t->marked & (KEYWEAK | VALUEWEAK));  /* (a black table: the bits are its traversal's) */
    e->asize = t->sizearray;
    e->lsize = t->lsizenode;
    e->node = t->node;
    e->array = t->array;
    t->marked |= LOGGED;
  }
  else return;
  if (t->array && slot >= t->array && slot < t->array + t->sizearray) x = (int)(slot - t->array);
  else {
    const Node *nd = (const Node *)((const char *)slot - offsetof(Node, i_val));
    ptrdiff_t j = nd - t->node;
    if (t->node == G(L)->dummynode || j < 0 || j >= sizenode(t) || gval(gnode(t, j)) != slot) { e->full = 1; return; }
    x = -(int)j - 1;
  }
  if (e->n == e->cap) {
    unsigned int cap = e->cap ? e->cap * 2 : 8;
    int *v;
    if (cap > 64 && cap > (unsigned int)(t->sizearray + sizenode(t)) / 4) { e->full = 1; return; }
    v = (int *)luaM_nearrealloc(G(L)->inc, e->idx, cap * sizeof(int));
    if (v == NULL) { e->full = 1; return; }
    e->idx = v;
    e->cap = cap;
  }
  e->idx[e->n++] = x;
}

void luaC_inclogfull (lua_State *L, struct Table *t) {
  WLog *e = G(L)->inc ? wl_find(G(L)->inc, t) : NULL;
  if (e) e->full = 1;
}

static int wl_cmp (const void *a, const void *b) {  /* the full scan's order: array slots from the top, then nodes */
  int x = *(const int *)a, y = *(const int *)b;
  long long kx = x >= 0 ? (1LL << 31) + x : -(long long)x, ky = y >= 0 ? (1LL << 31) + y : -(long long)y;
  return kx < ky ? 1 : kx > ky ? -1 : 0;
}

/* (verify: the white children a scan would mark first, in order, without marking; full = every slot, else the log) */
static size_t wl_dry (Table *h, const int *idx, unsigned int n, int full, int mode, GCObject **out, size_t cap) {
  size_t k = 0, c;
  int i;
  const int wk = (mode & KEYWEAK) != 0, wv = (mode & VALUEWEAK) != 0;
#define DRY(o) { if (iscollectable(o) && iswhite(gcvalue(o))) { GCObject *x_ = gcvalue(o); \
    for (c = 0; c < k && out[c] != x_; c++) {} if (c == k && k < cap) out[k++] = x_; } }
  if (full) {
    if (!wv) for (i = h->sizearray; i--;) DRY(&h->array[i]);
    for (i = sizenode(h); i--;) { Node *nd = gnode(h, i); if (!ttisnil(gval(nd))) { if (!wk) DRY(gkey(nd)); if (!wv) DRY(gval(nd)); } }
  }
  else {
    unsigned int m;
    for (m = 0; m < n; m++) {
      if (idx[m] >= 0) { if (!wv) DRY(&h->array[idx[m]]) }
      else { Node *nd = gnode(h, -idx[m] - 1); if (!ttisnil(gval(nd))) { if (!wk) DRY(gkey(nd)); if (!wv) DRY(gval(nd)); } }
    }
  }
#undef DRY
  return k;
}

/* traversetable's scan from the log (the caller checked it applies); its children marked as the full scan would */
static lu_mem wl_scan (global_State *g, Table *h, WLog *e) {
  GCInc *inc = g->inc;
  unsigned int m, n = 0;
  if (e->n) {
    qsort(e->idx, e->n, sizeof(int), wl_cmp);
    for (m = 0; m < e->n; m++)
      if (n == 0 || e->idx[m] != e->idx[n - 1]) e->idx[n++] = e->idx[m];
  }
  if (inc->verifylog) {
    size_t cap = 4096, a, b;
    GCObject **x = (GCObject **)malloc(2 * cap * sizeof(GCObject *));
    if (x == NULL) abort();
    a = wl_dry(h, NULL, 0, 1, e->mode, x, cap);
    b = wl_dry(h, e->idx, n, 0, e->mode, x + cap, cap);
    if (a != b || memcmp(x, x + cap, a * sizeof(GCObject *)) != 0) {
      fprintf(stderr, "moho64 gc verifylog: table (serial %u, %d + %d slots, %u logged): the full scan finds %lu white "
              "children, the log %lu, or another order (cycle %lu)\n", (unsigned)h->serial, h->sizearray, sizenode(h),
              n, (unsigned long)a, (unsigned long)b, (unsigned long)inc->cycles);
      fflush(stderr);
      abort();
    }
    inc->vlogchecks++;
    inc->vlogchildren += a;
    free(x);
  }
  {  /* (the full scan's rules per slot: a weak-valued table's values and a weak-keyed table's keys are not marked) */
    const int wk = (e->mode & KEYWEAK) != 0, wv = (e->mode & VALUEWEAK) != 0;
    for (m = 0; m < n; m++) {
      int x = e->idx[m];
      if (x >= 0) { if (!wv) markobj(g, &h->array[x]) }
      else {
        Node *nd = gnode(h, -x - 1);
        if (!ttisnil(gval(nd))) {
          if (!wk) markobj(g, gkey(nd));
          if (!wv) markobj(g, gval(nd));
        }
      }
    }
  }
  inc->logscans++;
  inc->logslots += n;
  inc->logskipped += (lu_mem)(h->sizearray + sizenode(h));
  return n;
}

static void wl_report (GCInc *inc) {
  if (inc->verifylog || inc->logstats)
    fprintf(stderr, "moho64 gc written slots: %lu re-traversals from the log (%lu slots looked at of %lu), %lu in full;"
            " verified %lu (%lu white children equal); logs of stores that did not happen %lu, stale at a cycle's start %lu\n", (unsigned long)inc->logscans,
            (unsigned long)inc->logslots, (unsigned long)inc->logskipped, (unsigned long)inc->logfull,
            (unsigned long)inc->vlogchecks, (unsigned long)inc->vlogchildren, (unsigned long)inc->wlleft,
            (unsigned long)inc->wlstale);
}

/* a table: as lgc.c's traversetable (weak modes the same). A weak table is also entered in the weak array (once a
** cycle; cleared at the atomic step) and otherwise is a table like any other: it turns black, and a write turns it
** gray again (luaC_incbarriert), so that its strong part is traversed again before the atomic step, or at it. */
static lu_mem traversetable (global_State *g, Table *h) {
  GCInc *inc = g->inc;
  int i;
  int weakkey = 0, weakvalue = 0;
  const TObject *mode;
  WLog *e = NULL;
  if (h->marked & LOGGED) {  /* written since its traversal, the stores logged (option 2) */
    h->marked &= cast(lu_byte, ~LOGGED);
    e = wl_find(inc, h);
    if (e && (e->full || e->asize != h->sizearray || e->lsize != h->lsizenode || e->node != h->node ||
              e->array != h->array)) {
      wl_remove(inc, e);
      e = NULL;
    }
    if (e == NULL) inc->logfull++;
  }
  markgco(g, h->metatable);
  mode = gfasttm(g, h->metatable, TM_MODE);
  h->marked &= cast(lu_byte, ~(KEYWEAK | VALUEWEAK));
  if (mode && ttisstring(mode)) {
    weakkey = (strchr(svalue(mode), 'k') != NULL);
    weakvalue = (strchr(svalue(mode), 'v') != NULL);
    if (weakkey || weakvalue) {
      h->marked |= cast(lu_byte, (weakkey ? KEYWEAK : 0) | (weakvalue ? VALUEWEAK : 0));
      if (!(h->marked & WEAKLISTED)) {
        h->marked |= WEAKLISTED;
        weakpush(inc, valtogco(h));
      }
    }
  }
  if (e) {
    /* only the written slots: the same marks in the same order. The table's mode must be the one its last traversal
    ** had (the log's): then what that traversal marked is what this one would mark, but for the written slots. */
    if (((weakkey ? KEYWEAK : 0) | (weakvalue ? VALUEWEAK : 0)) == e->mode) {
      lu_mem n = wl_scan(g, h, e);
      wl_remove(inc, e);
      gray2black(valtogco(h));
      inc->visits += n;
      return 1 + n / 16;
    }
    wl_remove(inc, e);
    inc->logfull++;
  }
  if (!weakvalue) {
    i = h->sizearray;
    while (i--) markobj(g, &h->array[i]);
  }
  i = sizenode(h);
  while (i--) {
    Node *n = gnode(h, i);
    if (!ttisnil(gval(n))) {
      if (!weakkey) markobj(g, gkey(n));
      if (!weakvalue) markobj(g, gval(n));
    }
  }
  gray2black(valtogco(h));
  inc->visits += (lu_mem)(h->sizearray + sizenode(h));
  return 1 + (lu_mem)(h->sizearray + sizenode(h)) / 16;
}

static lu_mem traverseclosure (global_State *g, Closure *cl) {
  int i;
  if (cl->c.isC) {
    for (i = 0; i < cl->c.nupvalues; i++) markobj(g, &cl->c.upvalue[i]);
  }
  else {
    markobj(g, &cl->l.g);
    markgco(g, cl->l.p);
    for (i = 0; i < cl->l.nupvalues; i++) {
      UpVal *uv = cl->l.upvals[i];
      if (uv->v == &uv->value) markgco(g, uv);  /* closed: in the heap */
      /* (open: its value is in a stack, marked with the thread) */
    }
  }
  gray2black(valtogco(cl));
  return 1 + cl->c.nupvalues / 8;
}

static lu_mem traverseproto (global_State *g, Proto *f) {
  int i;
  markgco(g, f->source);
  for (i = 0; i < f->sizek; i++) markobj(g, f->k + i);
  for (i = 0; i < f->sizeupvalues; i++) markgco(g, f->upvalues[i]);
  for (i = 0; i < f->sizep; i++) markgco(g, f->p[i]);
  for (i = 0; i < f->sizelocvars; i++) markgco(g, f->locvars[i].varname);
  gray2black(valtogco(f));
  return 1 + (lu_mem)(f->sizek + f->sizep + f->sizelocvars) / 16;
}

/* a thread: its globals and the live part of its stack. It stays gray (on grayagain): re-traversed at the atomic
** step, where lgc.c's clearing above the top and stack shrinking also happen (atomic != 0). */
static lu_mem traversethread (lua_State *L, global_State *g, lua_State *th, int atomic) {
  StkId o, lim;
  CallInfo *ci;
  markobj(g, gt(th));
  lim = th->top;
  for (ci = th->base_ci; ci <= th->ci; ci++)
    if (!(ci->state & CI_C) && lim < ci->top) lim = ci->top;
  for (o = th->stack; o < th->top; o++) markobj(g, o);
  g->inc->visits += (lu_mem)(lim - th->stack) + 1;
  if (atomic) {
    for (; o <= lim; o++) setnilvalue(o);
    {  /* lgc.c checkstacksizes */
      int used = th->ci - th->base_ci;
      if (4*used < th->size_ci && 2*BASIC_CI_SIZE < th->size_ci) luaD_reallocCI(th, th->size_ci/2);
      used = lim - th->stack;
      if (4*used < th->stacksize && 2*(BASIC_STACK_SIZE+EXTRA_STACK) < th->stacksize)
        luaD_reallocstack(th, th->stacksize/2);
    }
  }
  UNUSED(L);
  return 1 + (lu_mem)(th->top - th->stack) / 16;
}

/* traverse one gray object; returns its cost in units */
static lu_mem propagateone (lua_State *L, global_State *g, int atomic) {
  GCInc *inc = g->inc;
  GCObject *o = inc->gray;
  switch (o->gch.tt) {
    case LUA_TTABLE: inc->gray = gcotoh(o)->gclist; return traversetable(g, gcotoh(o));
    case LUA_TFUNCTION: inc->gray = gcotocl(o)->c.gclist; return traverseclosure(g, gcotocl(o));
    case LUA_TPROTO: inc->gray = gcotop(o)->gclist; return traverseproto(g, gcotop(o));
    case LUA_TTHREAD: {
      lua_State *th = gcototh(o);
      inc->gray = th->gclist;
      if (!atomic) {  /* stays gray: once more at the atomic step */
        th->gclist = inc->grayagain;
        inc->grayagain = o;
        if (inc->verifyorder) vpush(inc, o);
      }
      return traversethread(L, g, th, atomic);
    }
    default: lua_assert(0); return 1;
  }
}

static lu_mem propagateall (lua_State *L, global_State *g, int atomic) {
  lu_mem u = 0;
  while (g->inc->gray) u += propagateone(L, g, atomic);
  return u;
}

/* the roots' values. The main thread is no heap object (not in rootgc; black and fixed, so that no value that
** names it puts it on a list): it is traversed directly, at the start and again at the atomic step. */
static lu_mem markroots (lua_State *L, global_State *g, int atomic) {
  int t;
  markobj(g, defaultmeta(L));
  markobj(g, registry(L));
  for (t = 0; t <= NUM_TAGS; t++) markobj(g, &g->defmeta[t]);
  if (L != g->mainthread) markgco(g, L);  /* (an emergency inside a coroutine) */
  return traversethread(L, g, g->mainthread, atomic);
}


/* ---- weak tables (lgc.c's clearing, unchanged in effect) ---- */

static int valmarked (const TObject *o) {
  if (ttisstring(o)) {  /* strings are values, never weak: keep them */
    GCObject *s = gcvalue(o);
    if (iswhite(s)) { white2gray(s); gray2black(s); }
  }
  return !iscollectable(o) || !iswhite(gcvalue(o));
}

static void removekey (Node *n) {
  setnilvalue(gval(n));
  if (iscollectable(gkey(n))) setttype(gkey(n), LUA_TNONE);  /* dead key */
}

/* valmarked for the pool's tasks: the same answer and the same marks. A string may be held by weak tables of two
** tasks: its colour is read and turned black with atomic byte operations, so that both find it black after (marks are
** only ever added here, so the result does not depend on which task comes first). */
#if defined(__GNUC__) || defined(__clang__)
#define MARKED_LOAD(s)	__atomic_load_n(&(s)->gch.marked, __ATOMIC_RELAXED)
#define MARK_BLACK(s)	(__atomic_fetch_and(&(s)->gch.marked, cast(lu_byte, ~WHITES), __ATOMIC_RELAXED), \
			 __atomic_fetch_or(&(s)->gch.marked, cast(lu_byte, BLACK), __ATOMIC_RELAXED))
#define PREFETCH(p)	__builtin_prefetch(p)
#else
#define MARKED_LOAD(s)	((s)->gch.marked)
#define MARK_BLACK(s)	(white2gray(s), gray2black(s))
#define PREFETCH(p)	((void)0)
#endif
static int valmarked_task (const TObject *o) {
  if (ttisstring(o)) {
    GCObject *s = gcvalue(o);
    if (MARKED_LOAD(s) & WHITES) MARK_BLACK(s);
    return 1;  /* (black now: a string is never cleared) */
  }
  return !iscollectable(o) || !iswhite(gcvalue(o));
}

/* one weak table's clearing: its own slots, and the strings it keeps marked (nothing else is written) */
static void clearone (Table *h, int (*marked) (const TObject *)) {
  int i;
  if (!(h->marked & (KEYWEAK | VALUEWEAK))) return;  /* (no longer weak: traversed again at the atomic step) */
  h->wstamp++;  /* (moho64: Table::wstamp; each weak table is cleared by one task) */
  if (h->marked & VALUEWEAK) {
    i = h->sizearray;
    while (i--) {
      TObject *o = &h->array[i];
      if (!marked(o)) setnilvalue(o);
    }
  }
  i = sizenode(h);
  while (i--) {
    Node *n = gnode(h, i);
    if (ttisnil(gval(n))) continue;
    if (((h->marked & KEYWEAK) && !marked(gkey(n))) || ((h->marked & VALUEWEAK) && !marked(gval(n))))
      removekey(n);
  }
}

/* The pool's task over weak tables [lo, hi). The cost is the memory (each table's header and slots, then the objects
** its live slots hold, ~30 ns a slot in Chris's game): the next tables' headers and slot arrays are fetched ahead. */
#define AHEAD 8
static void cleartask (void *ctx, size_t lo, size_t hi) {
  GCInc *inc = (GCInc *)ctx;
  size_t k;
  for (k = lo; k < hi && k < lo + 2 * AHEAD; k++) PREFETCH(inc->weakv[k]);
  for (k = lo; k < hi; k++) {
    if (k + 2 * AHEAD < hi) PREFETCH(inc->weakv[k + 2 * AHEAD]);
    if (k + AHEAD < hi) {
      Table *a = gcotoh(inc->weakv[k + AHEAD]);
      PREFETCH(a->node);
      PREFETCH(a->array);
    }
    clearone(gcotoh(inc->weakv[k]), valmarked_task);
  }
}

static void clearweak (GCInc *inc) {
  size_t k;
  if (inc->parfor && inc->nweak >= inc->parmin)
    inc->parfor(inc->parhost, "lua: weak tables cleared", inc->nweak, 256, cleartask, inc);
  else
    for (k = 0; k < inc->nweak; k++) clearone(gcotoh(inc->weakv[k]), valmarked);
  inc->nweak = 0;
}


/* ---- the barriers (lgc.h) ---- */

void luaC_incbarriert (lua_State *L, struct Table *t) {
  GCInc *inc = INC(L);
  if (inc->state == GCSpropagate && isblack(valtogco(t))) {
    inc->rebacks++;
    black2gray(valtogco(t));
    t->gclist = inc->grayagain;
    inc->grayagain = valtogco(t);
    if (inc->verifyorder) vpush(inc, valtogco(t));
  }
}

void luaC_incbarrierf (lua_State *L, GCObject *o, GCObject *v) {
  global_State *g = G(L);
  if (g->inc->state == GCSpropagate && iswhite(v) && (o == NULL || isblack(o))) reallymark(g, v);
}

/* an upvalue closes (lfunc.c luaF_close) and enters the heap: while marking it is made black and its value marked
** (closures already traversed point at it); otherwise it gets the current white (a sweep frees the other one) */
void luaC_linkupval (lua_State *L, GCObject *o) {
  global_State *g = G(L);
  if (!g->inc) {
    luaC_link(L, o, LUA_TUPVAL);
    return;
  }
  luaC_link(L, o, LUA_TUPVAL);  /* the current white, counted */
  if (g->inc->state == GCSpropagate) reallymark(g, o);
}

/* the mark of a new object (classic: udata 1 = "not finalized" in lgc.c's sense) */
lu_byte luaC_newmark (lua_State *L, lu_byte udata) {
  GCInc *inc = INC(L);
  UNUSED(udata);
  inc->nobjects++;
  inc->made++;
  if (inc->nobjects >= inc->ceiling ||  /* the emergency, at the next luaC_checkGC */
      (inc->loading && inc->nobjects >= 2 * inc->estimate))  /* (loading: as classic's threshold, twice what is
                                                                ** alive, by count; never by `pause', which a check
                                                                ** may set to 100: then every new object would start
                                                                ** a cycle) */
    G(L)->GCthreshold = 0;
  return inc->currentwhite;
}


/* ---- sweeping ---- */

static void freeobj (lua_State *L, GCObject *o) {
  switch (o->gch.tt) {
    case LUA_TPROTO: luaF_freeproto(L, gcotop(o)); break;
    case LUA_TFUNCTION: luaF_freeclosure(L, gcotocl(o)); break;
    case LUA_TUPVAL: luaM_freelem(L, gcotouv(o)); break;
    case LUA_TTABLE: luaH_free(L, gcotoh(o)); break;
    case LUA_TTHREAD: luaE_freethread(L, gcototh(o)); break;
    case LUA_TSTRING: luaM_free(L, o, sizestring(gcotots(o)->tsv.len)); break;
    case LUA_TUSERDATA: luaM_free(L, o, sizeudata(gcotou(o)->uv.len)); break;
    default: lua_assert(0);
  }
}

/* sweep up to `count' objects of the list at *p; returns where it stopped (NULL at the end) */
static GCObject **sweeplist (lua_State *L, GCObject **p, lu_mem count, lu_mem *done) {
  global_State *g = G(L);
  GCObject *curr;
  while ((curr = *p) != NULL && *done < count) {
    (*done)++;
    if (isdead(g, curr)) {
      if (curr->gch.tt == LUA_TUSERDATA && !(curr->gch.marked & FINALIZED) &&
          fasttm(L, gcotou(curr)->uv.metatable, TM_GC) != NULL)  /* (its metatable: swept later, with rootgc) */
        fprintf(stderr, "moho64 gc: a userdata with __gc: its finaliser is not run by the incremental collector\n");
      *p = curr->gch.next;
      g->inc->nobjects--;
      g->inc->freed++;
      freeobj(L, curr);
    }
    else {
      if (curr->gch.tt == LUA_TTABLE) curr->gch.marked &= cast(lu_byte, ~(KEYWEAK | VALUEWEAK | WEAKLISTED));
      makewhite(g, curr);
      p = &curr->gch.next;
    }
  }
  return curr == NULL ? NULL : p;
}

static void checksizes (lua_State *L) {  /* lgc.c checkSizes, without the threshold */
  global_State *g = G(L);
  if (g->strt.nuse < cast(ls_nstr, g->strt.size/4) && g->strt.size > MINSTRTABSIZE*2)
    luaS_resize(L, g->strt.size/2);
  if (luaZ_sizebuffer(&g->buff) > LUA_MINBUFFER*2)
    luaZ_resizebuffer(L, &g->buff, luaZ_sizebuffer(&g->buff) / 2);
}


/* ---- the verification (MOHO64_GC_VERIFY): a side walk from the roots by lgc.c's rules ---- */

typedef struct PtrSet { GCObject **slot; size_t size, n; } PtrSet;

static int ps_add (PtrSet *s, GCObject *o) {  /* 1 if new */
  size_t i;
  if ((s->n + 1) * 2 > s->size) {
    PtrSet t;
    size_t j;
    t.size = s->size ? s->size * 2 : 1u << 16;
    t.n = 0;
    t.slot = (GCObject **)calloc(t.size, sizeof(GCObject *));
    for (j = 0; j < s->size; j++) if (s->slot[j]) ps_add(&t, s->slot[j]);
    free(s->slot);
    *s = t;
  }
  i = ((size_t)o >> 4) * 2654435761u % s->size;
  while (s->slot[i]) {
    if (s->slot[i] == o) return 0;
    i = (i + 1) % s->size;
  }
  s->slot[i] = o;
  s->n++;
  return 1;
}

typedef struct Verify { PtrSet seen; GCObject **stack; size_t n, cap; lu_mem bad; } Verify;

static void v_push (global_State *g, Verify *v, GCObject *o) {
  if (o == NULL || !ps_add(&v->seen, o)) return;
  if (iswhite(o) && !(o->gch.marked & FIXED)) {
    if (v->bad < 8)
      fprintf(stderr, "moho64 gc verify: a reachable object is white (type %d, marked 0x%x)\n", o->gch.tt, o->gch.marked);
    v->bad++;
  }
  if (v->n == v->cap) {
    v->cap = v->cap ? v->cap * 2 : 1u << 16;
    v->stack = (GCObject **)realloc(v->stack, v->cap * sizeof(GCObject *));
  }
  v->stack[v->n++] = o;
}
#define v_pushv(g,v,o)	{ if (iscollectable(o)) v_push(g, v, gcvalue(o)); }

static lu_mem verify (lua_State *L, global_State *g) {
  Verify v;
  int t;
  memset(&v, 0, sizeof v);
  v_pushv(g, &v, defaultmeta(L));
  v_pushv(g, &v, registry(L));
  for (t = 0; t <= NUM_TAGS; t++) v_pushv(g, &v, &g->defmeta[t]);
  v_push(g, &v, valtogco(g->mainthread));
  while (v.n) {
    GCObject *o = v.stack[--v.n];
    int i;
    switch (o->gch.tt) {
      case LUA_TUSERDATA: v_push(g, &v, valtogco(gcotou(o)->uv.metatable)); break;
      case LUA_TUPVAL: v_pushv(g, &v, gcotouv(o)->v); break;
      case LUA_TTABLE: {
        Table *h = gcotoh(o);
        const TObject *mode;
        int wk = 0, wv = 0;
        if (h->metatable) v_push(g, &v, valtogco(h->metatable));
        mode = gfasttm(g, h->metatable, TM_MODE);
        if (mode && ttisstring(mode)) {
          wk = strchr(svalue(mode), 'k') != NULL;
          wv = strchr(svalue(mode), 'v') != NULL;
        }
        if (!wv) for (i = 0; i < h->sizearray; i++) v_pushv(g, &v, &h->array[i]);
        for (i = 0; i < sizenode(h); i++) {
          Node *n = gnode(h, i);
          if (ttisnil(gval(n))) continue;
          if (!wk || ttisstring(gkey(n))) v_pushv(g, &v, gkey(n));
          if (!wv || ttisstring(gval(n))) v_pushv(g, &v, gval(n));
        }
        break;
      }
      case LUA_TFUNCTION: {
        Closure *cl = gcotocl(o);
        if (cl->c.isC) { for (i = 0; i < cl->c.nupvalues; i++) v_pushv(g, &v, &cl->c.upvalue[i]); }
        else {
          v_pushv(g, &v, &cl->l.g);
          v_push(g, &v, valtogco(cl->l.p));
          for (i = 0; i < cl->l.nupvalues; i++) {
            UpVal *uv = cl->l.upvals[i];
            if (uv->v == &uv->value) v_push(g, &v, valtogco(uv));
          }
        }
        break;
      }
      case LUA_TTHREAD: {
        lua_State *th = gcototh(o);
        StkId s;
        v_pushv(g, &v, gt(th));
        for (s = th->stack; s < th->top; s++) v_pushv(g, &v, s);
        break;
      }
      case LUA_TPROTO: {
        Proto *f = gcotop(o);
        if (f->source) v_push(g, &v, valtogco(f->source));
        for (i = 0; i < f->sizek; i++) v_pushv(g, &v, f->k + i);
        for (i = 0; i < f->sizeupvalues; i++) if (f->upvalues[i]) v_push(g, &v, valtogco(f->upvalues[i]));
        for (i = 0; i < f->sizep; i++) v_push(g, &v, valtogco(f->p[i]));
        for (i = 0; i < f->sizelocvars; i++) if (f->locvars[i].varname) v_push(g, &v, valtogco(f->locvars[i].varname));
        break;
      }
      default: break;
    }
  }
  free(v.seen.slot);
  free(v.stack);
  return v.bad;
}


/* ---- the cycle ---- */

/* a table's weak mode now, as traversetable reads it (KEYWEAK | VALUEWEAK) */
static int weakmode (global_State *g, Table *h) {
  const TObject *mode = gfasttm(g, h->metatable, TM_MODE);
  int m = 0;
  if (mode && ttisstring(mode)) {
    if (strchr(svalue(mode), 'k') != NULL) m |= KEYWEAK;
    if (strchr(svalue(mode), 'v') != NULL) m |= VALUEWEAK;
  }
  return m;
}

/* ---- grayagain's waiting threads (option 1, e1e 2026-11-07) ----
** Every thread traversed while marking stays gray on grayagain until the atomic step, and regraytables (each time the
** gray list runs empty) walked the whole list to take the written tables out, leaving the threads in reversed order:
** B3-16k's ~24 k threads, ~200 ns each (cache misses), ~73% of its marking. Now regraytables walks only what was put
** on grayagain since its last call; the threads it leaves join `waiting', which keeps the order the list had: the old
** walk made the list reverse(old threads) ++ reverse(new threads), so here the deque's direction flips and the new
** threads go on its far end. The atomic step links grayagain ++ waiting into the one list it always got. */
static void wfail (void) {
  fprintf(stderr, "moho64 gc: out of memory for the waiting threads\n");
  abort();
}

static void wreserve (GCInc *inc, size_t front, size_t back) {  /* room for `front' before wlo and `back' after whi */
  if (inc->wlo >= front && inc->wcap - inc->whi >= back) return;
  {
    size_t n = inc->whi - inc->wlo;
    size_t cap = inc->wcap ? inc->wcap : 1024;
    size_t lo;
    GCObject **v;
    while (cap < 2 * (n + front + back) + 64) cap *= 2;
    v = (GCObject **)luaM_nearrealloc(inc, NULL, cap * sizeof(GCObject *));
    if (v == NULL) wfail();
    lo = (cap - n) / 2;
    if (lo < front) lo = front;
    if (n) memcpy(v + lo, inc->waiting + inc->wlo, n * sizeof(GCObject *));
    free(inc->waiting);
    inc->waiting = v;
    inc->wcap = cap;
    inc->wlo = lo;
    inc->whi = lo + n;
  }
}

/* (verify: the old list's operations on vlist, head first) */
static void vpush (GCInc *inc, GCObject *o) {
  if (inc->vn == inc->vcap) {
    size_t cap = inc->vcap ? inc->vcap * 2 : 1024;
    GCObject **v = (GCObject **)luaM_nearrealloc(inc, inc->vlist, cap * sizeof(GCObject *));
    if (v == NULL) wfail();
    inc->vlist = v;
    inc->vcap = cap;
  }
  memmove(inc->vlist + 1, inc->vlist, inc->vn * sizeof(GCObject *));
  inc->vlist[0] = o;
  inc->vn++;
}

static void vregray (GCInc *inc) {  /* the old regraytables: tables out, the threads left reversed */
  size_t i, n = 0;
  for (i = 0; i < inc->vn; i++)
    if (inc->vlist[i]->gch.tt != LUA_TTABLE) inc->vlist[n++] = inc->vlist[i];
  for (i = 0; i < n / 2; i++) {
    GCObject *t = inc->vlist[i];
    inc->vlist[i] = inc->vlist[n - 1 - i];
    inc->vlist[n - 1 - i] = t;
  }
  inc->vn = n;
}

/* grayagain's next link of o */
#define AGAINNEXT(o)	((o)->gch.tt == LUA_TTABLE ? &gcotoh(o)->gclist : &gcototh(o)->gclist)

/* the whole grayagain list (as the old code had it) on inc->grayagain, `waiting' emptied */
static void joinwaiting (GCInc *inc) {
  GCObject *head = NULL, **tail = &head;
  size_t k, n = inc->whi - inc->wlo;
  for (k = 0; k < n; k++) {
    GCObject *o = inc->wrev ? inc->waiting[inc->whi - 1 - k] : inc->waiting[inc->wlo + k];
    *tail = o;
    tail = AGAINNEXT(o);
  }
  *tail = NULL;
  if (inc->grayagain == NULL) inc->grayagain = head;
  else {
    GCObject *o = inc->grayagain;
    while (*AGAINNEXT(o)) o = *AGAINNEXT(o);
    *AGAINNEXT(o) = head;
  }
  inc->wlo = inc->whi = inc->wcap / 2;
  inc->wrev = 0;
  if (inc->verifyorder) {  /* the same list, object for object? */
    GCObject *o = inc->grayagain;
    size_t i = 0;
    for (; o && i < inc->vn; o = *AGAINNEXT(o), i++)
      if (o != inc->vlist[i]) break;
    if (o != NULL || i != inc->vn) {
      fprintf(stderr, "moho64 gc verify: grayagain at the atomic step differs from the old list at entry %lu of %lu "
              "(cycle %lu)\n", (unsigned long)i, (unsigned long)inc->vn, (unsigned long)inc->cycles);
      fflush(stderr);
      abort();
    }
    inc->vchecks++;
    inc->ventries += (unsigned long)inc->vn;
    inc->vn = 0;
  }
}

static void vreport (GCInc *inc) {
  if (inc->verifyorder)
    fprintf(stderr, "moho64 gc verifyorder: %lu atomic steps checked, %lu grayagain entries equal\n", inc->vchecks,
            inc->ventries);
}

static void startcycle (lua_State *L, global_State *g) {
  GCInc *inc = g->inc;
  inc->gray = inc->grayagain = NULL;
  inc->wlo = inc->whi = inc->wcap / 2;
  inc->wrev = 0;
  inc->vn = 0;
  if (inc->wln) {  /* (never: the atomic step drops them; a sweep may have freed their tables, so only the logs go, and
                   ** a LOGGED bit left on a table finds no log: its next traversal scans in full) */
    size_t k;
    for (k = 0; k < inc->wlcap; k++)
      if (inc->wl[k].t) { free(inc->wl[k].idx); inc->wl[k].t = NULL; inc->wlstale++; }
    inc->wln = 0;
  }
  inc->nweak = 0;
  markroots(L, g, 0);
  inc->state = GCSpropagate;
}

/* MOHO64_GC_PHASES (statistics only): wall time in microseconds, units and slots looked at, per part */
#define NPH 8
typedef struct Phases { double t0; double us[NPH]; lu_mem vis[NPH], un[NPH], n[NPH]; int k; } Phases;
static double nowus (void) {
  struct timespec ts;
#if defined(_WIN32)
  timespec_get(&ts, TIME_UTC);
#else
  clock_gettime(CLOCK_MONOTONIC, &ts);  /* (timespec_get is C11: not declared by glibc under -std=c99) */
#endif
  return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}
static void ph_begin (GCInc *inc, Phases *p) {
  memset(p, 0, sizeof *p);
  if (inc->phases) { inc->visits = 0; p->t0 = nowus(); }
}
static void ph_mark (GCInc *inc, Phases *p, lu_mem units, lu_mem n) {
  if (inc->phases && p->k < NPH - 1) {
    double t = nowus();
    p->us[p->k] = t - p->t0; p->vis[p->k] = inc->visits; p->un[p->k] = units; p->n[p->k] = n;
    p->t0 = t; inc->visits = 0; p->k++;
  }
}

/* The atomic step: what is still gray, the roots, then grayagain (the threads, and the tables written since the last
** pre-pass); the weak tables whose mode changed are traversed again; then lgc.c's clearing of the weak tables (udata
** with a __gc: none in the sim's scripts, reported by the sweep); then the white flips and the sweep begins.
** B1 (Seton's, M28 armies; 2.6 M objects, 56 k weak tables): ~7 k units, ~10 ms, of it the clearing ~6 ms. */
/* The pool's task: weak tables [lo, hi)'s modes as weakmode reads them, without gfasttm's write of the metatable's
** "no __mode" cache bit (WRES_NOMODE asks the caller to set it, as weakmode would have). */
#define WRES_NOMODE	(1<<0)
static void modetask (void *ctx, size_t lo, size_t hi) {
  GCInc *inc = (GCInc *)ctx;
  global_State *g = inc->g;
  size_t k;
  for (k = lo; k < hi; k++) {
    Table *mt;
    lu_byte r = 0;
    if (k + AHEAD < hi) PREFETCH(inc->weakv[k + AHEAD]);
    mt = gcotoh(inc->weakv[k])->metatable;
    if (!(mt->flags & (1u<<TM_MODE))) {
      const TObject *mode = luaH_getstr(mt, g->tmname[TM_MODE]);
      if (ttisnil(mode)) r = WRES_NOMODE;
      else if (ttisstring(mode)) {
        if (strchr(svalue(mode), 'k') != NULL) r |= KEYWEAK;
        if (strchr(svalue(mode), 'v') != NULL) r |= VALUEWEAK;
      }
    }
    inc->wres[k] = r;
  }
}

static lu_mem atomic (lua_State *L, global_State *g) {
  GCInc *inc = g->inc;
  lu_mem u = 0, pu;
  Phases ph;
  ph_begin(inc, &ph);
  pu = propagateall(L, g, 1);  /* (an emergency: what is still gray) */
  u += pu;
  ph_mark(inc, &ph, pu, 0);
  pu = markroots(L, g, 1);
  pu += propagateall(L, g, 1);
  u += pu;
  ph_mark(inc, &ph, pu, 0);
  joinwaiting(inc);  /* (grayagain as the old code had it: then as before) */
  if (inc->phases) {  /* (statistics: the threads and the tables on grayagain) */
    GCObject *o = inc->grayagain;
    while (o) {
      if (o->gch.tt == LUA_TTABLE) { ph.vis[NPH-1]++; o = gcotoh(o)->gclist; }
      else { ph.n[NPH-1]++; o = gcototh(o)->gclist; }
    }
  }
  inc->gray = inc->grayagain;  /* threads, and tables written since they were traversed */
  inc->grayagain = NULL;
  {
    lu_mem r = propagateall(L, g, 1);
    u += r;
    inc->lastregray = r;
    if (r > inc->maxregray) inc->maxregray = r;
    inc->lastrebacks = inc->rebacks;
    if (inc->rebacks > inc->maxrebacks) inc->maxrebacks = inc->rebacks;
    inc->rebacks = 0;
    ph_mark(inc, &ph, r, 0);
  }
  {  /* weak tables: those written since their traversal were traversed again with the gray tables above; one
     ** whose mode changed since (a new metatable, or a __mode written) is traversed again now, its mode read again */
    size_t k = 0;
    Table *lastmt = NULL;
    int lastm = -1;
    /* With the pool: every listed table's mode read first, on the pool (reading only), then here, in the array's
    ** order, the cache bits set and the changed tables traversed again, as the loop below does; the loop then goes on
    ** from the first table those traversals listed (nearly always none). The same tables are traversed again in the
    ** same order, and the same cache bits set. */
    if (inc->parfor && inc->nweak >= inc->parmin) {
      size_t n0 = inc->nweak;
      if (inc->capres < n0) {
        lu_byte *r = (lu_byte *)luaM_nearrealloc(inc, inc->wres, inc->capweak);  /* (outside Lua's byte count, as weakv) */
        if (r == NULL) { fprintf(stderr, "moho64 gc: out of memory for the weak tables\n"); abort(); }
        inc->wres = r;
        inc->capres = inc->capweak;
      }
      inc->g = g;
      inc->parfor(inc->parhost, "lua: weak tables' modes", n0, 512, modetask, inc);
      for (k = 0; k < n0; k++) {
        Table *h = gcotoh(inc->weakv[k]);
        if (inc->wres[k] & WRES_NOMODE) h->metatable->flags |= cast(lu_byte, 1u<<TM_MODE);
        if ((inc->wres[k] & (KEYWEAK | VALUEWEAK)) != (h->marked & (KEYWEAK | VALUEWEAK))) {
          black2gray(valtogco(h));
          h->gclist = inc->gray;
          inc->gray = valtogco(h);
          u += propagateall(L, g, 1);
        }
      }
    }
    for (; k < inc->nweak; k++) {
      Table *h = gcotoh(inc->weakv[k]);
      int m;
      if (h->metatable == lastmt && lastm >= 0) m = lastm;  /* (most share a few metatables, unchanged meanwhile) */
      else { m = weakmode(g, h); lastmt = h->metatable; lastm = m; }
      if (m != (h->marked & (KEYWEAK | VALUEWEAK))) {
        black2gray(valtogco(h));
        h->gclist = inc->gray;
        inc->gray = valtogco(h);
        u += propagateall(L, g, 1);
      }
    }
    ph_mark(inc, &ph, 0, inc->nweak);
  }
  /* (udata with a __gc: none in the sim's scripts; the sweep reports one, see sweeplist) */
  ph_mark(inc, &ph, 0, 0);
  if (inc->phases) {  /* (statistics: the slots clearweak looks at) */
    size_t k;
    for (k = 0; k < inc->nweak; k++)
      inc->visits += (lu_mem)(gcotoh(inc->weakv[k])->sizearray + sizenode(gcotoh(inc->weakv[k])));
  }
  clearweak(inc);
  if (inc->wln) wl_clear(inc);  /* (the written slots' logs of stores that did not happen, see wl_clear) */
  ph_mark(inc, &ph, 0, 0);
  /* (the check: after the clearing, which marks the strings a weak table keeps; before the flip) */
  if (inc->verify) {
    lu_mem bad = verify(L, g);
    inc->verifyfails += bad;
    if (bad) fprintf(stderr, "moho64 gc verify: cycle %lu: %lu reachable objects white\n",
                     (unsigned long)inc->cycles, (unsigned long)bad);
  }
  inc->atatomic = inc->nobjects;
  inc->freed = 0;
  inc->currentwhite = cast(lu_byte, otherwhite(g));  /* the flip: what is still the old white is dead */
  inc->sweepstr = 0;
  inc->sweepgc = &g->rootgc;
  inc->sweepud = &g->rootudata;
  inc->state = GCSsweepstring;
  if (inc->phases)
    fprintf(stderr, "moho64 gc phases: cycle %lu objects %lu units %lu threads %lu written-tables %lu |"
            " left %.0fus %lu/%lu | roots %.0fus %lu/%lu | grayagain %.0fus %lu/%lu | weak(%lu) %.0fus %lu/%lu |"
            " udata %.0fus | clear %.0fus %lu\n",
            (unsigned long)inc->cycles, (unsigned long)inc->nobjects, (unsigned long)u, (unsigned long)ph.n[NPH-1],
            (unsigned long)ph.vis[NPH-1],
            ph.us[0], (unsigned long)ph.un[0], (unsigned long)ph.vis[0],
            ph.us[1], (unsigned long)ph.un[1], (unsigned long)ph.vis[1],
            ph.us[2], (unsigned long)ph.un[2], (unsigned long)ph.vis[2],
            (unsigned long)ph.n[3], ph.us[3], (unsigned long)ph.un[3], (unsigned long)ph.vis[3],
            ph.us[4], ph.us[5], (unsigned long)ph.vis[5]);
  return u;
}

/* The tables a barrier turned gray again go back on the gray list now, not at the atomic step (Lua 5.2's
** design re-traverses them early too): then the atomic step re-traverses only what was written in its own beat. A
** script AI writes the same big tables every beat (M28's maps and zone tables: B1, up to 170 k of the atomic step's
** 210 k units). Threads stay on grayagain: their stacks are re-traversed at the atomic step in any case.
** Returns the number of tables moved. */
static int regraytables (GCInc *inc) {
  GCObject *o = inc->grayagain;
  int n = 0;
  size_t nt = 0;
  /* the threads put on grayagain since the last call: the old walk's `threads' list, reversed (option 1) */
  for (o = inc->grayagain; o; o = *AGAINNEXT(o))
    if (o->gch.tt != LUA_TTABLE) nt++;
  inc->wrev = !inc->wrev;  /* reverse(the waiting threads) ... */
  if (nt) wreserve(inc, inc->wrev ? nt : 0, inc->wrev ? 0 : nt);
  {  /* ... ++ reverse(the new threads): in the list's order the last first, each on the far end */
    GCObject **tmp = nt ? (GCObject **)malloc(nt * sizeof(GCObject *)) : NULL;
    size_t k = 0;
    if (nt && tmp == NULL) wfail();
    o = inc->grayagain;
    while (o) {
      GCObject *next;
      if (o->gch.tt == LUA_TTABLE) {
        next = gcotoh(o)->gclist;
        gcotoh(o)->gclist = inc->gray;
        inc->gray = o;
        n++;
      }
      else {
        next = gcototh(o)->gclist;
        tmp[k++] = o;
      }
      o = next;
    }
    while (k--) {  /* the new threads from the last one: each after what the deque holds, in the list's order */
      if (inc->wrev) inc->waiting[--inc->wlo] = tmp[k];
      else inc->waiting[inc->whi++] = tmp[k];
    }
    free(tmp);
  }
  inc->grayagain = NULL;
  if (inc->verifyorder) vregray(inc);
  return n;
}

/* one piece of work; returns its units (0: the marking is done and waits for an atomic point) */
static lu_mem singlestep (lua_State *L, global_State *g, lu_mem budget, int point) {
  GCInc *inc = g->inc;
  switch (inc->state) {
    case GCSpropagate: {
      if (inc->gray) return propagateone(L, g, 0);
      if (regraytables(inc)) return 1;  /* (then traversed by the next steps) */
      if (!point) return 0;  /* the atomic step only on the original's collection beats (tick % 70 == 0) */
      {
        lu_mem u = atomic(L, g);
        inc->lastatomic = u;
        if (u > inc->maxatomic) inc->maxatomic = u;
        return u;
      }
    }
    case GCSsweepstring: {
      /* The whole string table in this one step, whatever the budget. Where a string lands (its bucket) follows its
      ** text, and some texts hold addresses (tostring of a table: "table: 000005D7816DCC00", which FAF's repr and the
      ** AI brains' log lines make), so a step that stopped when `1 + n per bucket' reached the budget stopped at a
      ** bucket that moved from run to run: the strings freed by a beat's end, and after it the rootgc sweep's
      ** position and the object count (inc->nobjects, which the collector's budgets and triggers read) differed by a
      ** few between two runs of the same game (seen: lab_20261008_073633 with MOHO64_GC=incremental, beat 71 freed
      ** 9307-9316 objects, the count 1-3 apart at every later beat). Budgeting by buckets alone would fix where the
      ** step stops, but not the strings a script looks up again while dead: one found in a bucket not yet swept is
      ** revived (luaC_increvive), one whose bucket was swept is made again, and which of the two is again the
      ** bucket's. Swept in one step, no beat ends inside the string sweep. The units are the buckets plus the strings
      ** (the same sum in every run); budget only steers the next part. */
      lu_mem done = 0;
      while (inc->sweepstr < g->strt.size) {
        GCObject **p = &g->strt.hash[inc->sweepstr];
        lu_mem before = inc->nobjects;
        lu_mem n = 0;
        /* (the buckets ahead: a head is fetched 8 before its turn, its slot 32 before) */
        if (inc->sweepstr + 32 < g->strt.size) PREFETCH(&g->strt.hash[inc->sweepstr + 32]);
        if (inc->sweepstr + 8 < g->strt.size && g->strt.hash[inc->sweepstr + 8]) PREFETCH(g->strt.hash[inc->sweepstr + 8]);
        while (sweeplist(L, p, (lu_mem)-1, &n) != NULL) {}
        g->strt.nuse -= cast(ls_nstr, before - inc->nobjects);
        done += 1 + n;
        inc->sweepstr++;
      }
      if (inc->sweepstr >= g->strt.size) inc->state = GCSsweep;
      return done ? done : 1;
    }
    case GCSsweep: {
      lu_mem done = 0;
      if (inc->sweepud) inc->sweepud = sweeplist(L, inc->sweepud, budget, &done);
      if (!inc->sweepud && inc->sweepgc) inc->sweepgc = sweeplist(L, inc->sweepgc, budget, &done);
      if (!inc->sweepud && !inc->sweepgc) {  /* the cycle is over */
        checksizes(L);
        /* (not the count now: what was made during the sweep is not known to be alive, and counting it would raise
        ** every later trigger, as Lua 5.1's estimate also leaves it out) */
        inc->prevestimate = inc->estimate;
        inc->estimate = inc->atatomic - inc->freed;
        inc->cycles++;
        inc->state = GCSpause;
      }
      return done ? done : 1;
    }
    default: return 0;
  }
}

static lu_mem finishcycle (lua_State *L, global_State *g) {
  lu_mem u = 0;
  if (g->inc->state == GCSpause) startcycle(L, g);
  while (g->inc->state != GCSpause) u += singlestep(L, g, (lu_mem)-1, 1);
  return u;
}


/* ---- entry points ---- */

extern void (*lua_gpg_prof_gc)(lua_State *L, int end);  /* lapi.c (MOHO64_PROFILE_HITCH only) */

static int envint (const char *name, int def) {
  const char *s = getenv(name);
  return s && *s ? atoi(s) : def;
}

LUA_API void lua_gpg_setparfor (lua_State *L, lua_GpgParFor f, void *host, size_t minweak) {
  GCInc *inc = G(L)->inc;
  if (!inc) return;  /* (the classic collector: never) */
  inc->parfor = f;
  inc->parhost = host;
  inc->parmin = minweak;
}

LUA_API int lua_gpg_setgcmode (lua_State *L, int mode) {
  global_State *g = G(L);
  GCInc *inc;
  GCObject *o;
  int i;
  if (mode == 0) return g->inc == NULL;
  if (g->inc) return 1;
  inc = (GCInc *)calloc(1, sizeof(GCInc));
  if (!inc) return 0;
  inc->currentwhite = WHITE0;
  /* pause 300 / hard 600 (were 200 / 400): Chris's game 2 (27817 ticks, M28 variant, fixes on), both at once on a
  ** quiet PC (2026-10-28, pure C++ phases equal to 0.01 s), state identical over 29036 beats: collector cycles by
  ** tick 25200 45 vs 72, mean 0.94 vs 1.34 ms a beat, destroy+sync 38.4 vs 51.4 s (about -0.47 ms a tick), beats over
  ** 5 / 10 / 20 / 50 ms 716 / 42 / 2 / 0 vs 1357 / 55 / 0 / 0, longest beat 28.6 vs 19.9 ms, no step past `hard' in
  ** either. The price: peak working set 2290 vs 1954 MB (+340 MB). */
  inc->pause = envint("MOHO64_GC_PAUSE", 300);
  inc->stepmul = envint("MOHO64_GC_STEPMUL", 500);  /* (1000 until 2026-12-07: needed while re-traversals ate the budget) */
  inc->minstep = envint("MOHO64_GC_MINSTEP", 2000);
  inc->maxstep = envint("MOHO64_GC_MAXSTEP", 30000);  /* (B1: a marking unit ~0.13 us, a sweep unit ~0.08 us; was 60000) */
  inc->hard = envint("MOHO64_GC_HARD", 600);  /* (twice the pause, as 400 was to 200) */
  inc->ceiling = (lu_mem)envint("MOHO64_GC_CEILING", 64 << 20);
  inc->verify = envint("MOHO64_GC_VERIFY", 0);
  inc->phases = envint("MOHO64_GC_PHASES", 0);
  inc->verifyorder = envint("MOHO64_GC_VERIFYORDER", 0);
  inc->logon = envint("MOHO64_GC_WRITTENSLOTS", 1) != 0;
  inc->verifylog = envint("MOHO64_GC_VERIFYLOG", 0);
  inc->logstats = envint("MOHO64_GC_LOGSTATS", 0);
  g->inc = inc;
  /* every object so far (made by lua_open and the libraries) takes the current white; lgc.c's fixed strings stay
  ** fixed; udata keep lgc.c's "finalized" (its bit 1 clear) */
  for (o = g->rootgc; o; o = o->gch.next) { o->gch.marked = WHITE0; inc->nobjects++; }
  for (o = g->rootudata; o; o = o->gch.next) {
    o->gch.marked = cast(lu_byte, WHITE0 | ((o->gch.marked & (1<<1)) ? 0 : FINALIZED));
    inc->nobjects++;
  }
  for (i = 0; i < g->strt.size; i++)
    for (o = g->strt.hash[i]; o; o = o->gch.next) {
      o->gch.marked = cast(lu_byte, WHITE0 | ((o->gch.marked & CLASSICFIX) ? FIXED : 0));
      inc->nobjects++;
    }
  g->mainthread->marked = cast(lu_byte, BLACK | FIXED);
  inc->estimate = inc->prevestimate = inc->nobjects;
  inc->loading = 1;
  inc->state = GCSpause;
  g->GCthreshold = MAX_LUMEM;  /* luaC_checkGC never fires but for the emergency (luaC_newmark) */
  return 1;
}

/* The step at the end of a beat (where the original's AdvanceBeat step 19 collects, every 70 ticks).
** - A cycle starts on any beat once the objects reach `pause' % of those alive after the last cycle.
** - Marking proceeds by the budget: `stepmul' % of the objects made since the last step, at least `minstep', at most
**   `maxstep' (the rest carried as debt).
** - The atomic step runs only on a point beat (tick % 70 == 0), the first one after the marking is done: weak entries
**   then vanish only on beats where the original also collected. The sweep follows over the next beats.
** - The step that runs the atomic step ends with it (the sweep starts at the next beat).
** - Past `hard' % (of the larger of the last two estimates): the marking is behind; the budget is 4 x `maxstep' until
**   the cycle ends (no cycle at once: B1's one mid-game such cycle cost 104 ms).
** - Asked to finish (collectgarbage, MOHO64_GC_DUE): the marking is finished now, and the cycle is completed at the
**   next point beat. Only the memory emergency (luaC_incemergency) completes a cycle elsewhere. */
LUA_API void lua_gpg_gcstep (lua_State *L, int point) {
  global_State *g = G(L);
  GCInc *inc = g->inc;
  lu_mem want, budget, done = 0, hardbase;
  int worked = 0, urgent, behind, st0 = 0;
  lu_mem cyc0 = 0;
  double t0 = 0;
  if (inc == NULL) {  /* classic: the original's AdvanceBeat step 19, a full collection every 70 ticks */
    if (point) lua_setgcthreshold(L, 0);
    return;
  }
  inc->loading = 0;
  want = inc->made * (lu_mem)inc->stepmul / 100;
  if (want < (lu_mem)inc->minstep) want = (lu_mem)inc->minstep;
  want += inc->debt;
  budget = want > (lu_mem)inc->maxstep ? (lu_mem)inc->maxstep : want;
  inc->debt = want - budget;
  inc->made = 0;
  if (inc->state == GCSpause) {
    if (!inc->finishnow && inc->nobjects < inc->estimate / 100 * (lu_mem)inc->pause) {
      inc->debt = 0;
      inc->lastunits = 0;
      return;
    }
    startcycle(L, g);
  }
  if (lua_gpg_prof_gc) lua_gpg_prof_gc(L, 0);
  worked = 1;
  st0 = inc->state;
  cyc0 = inc->cycles;
  if (inc->phases) t0 = nowus();
  hardbase = inc->estimate > inc->prevestimate ? inc->estimate : inc->prevestimate;
  urgent = inc->finishnow;
  behind = !urgent && inc->nobjects >= hardbase / 100 * (lu_mem)inc->hard;
  if (urgent && point) {
    done = finishcycle(L, g);  /* the rest of the cycle now */
    inc->finishnow = 0;
    inc->debt = 0;
  }
  else {
    if (urgent) budget = (lu_mem)-1;  /* the marking now; the atomic step at the next point */
    else if (behind) budget = 4 * (lu_mem)inc->maxstep;
    while (done < budget && inc->state != GCSpause) {
      int before = inc->state;
      lu_mem u = singlestep(L, g, budget - done, point);
      if (u == 0) break;  /* marked; waiting for a point beat */
      done += u;
      if (before == GCSpropagate && inc->state != GCSpropagate) break;  /* the atomic step: enough for one beat */
    }
    if (inc->state == GCSpause || urgent || behind) inc->debt = 0;
  }
  inc->lastunits = done;
  if (done > inc->maxunits) inc->maxunits = done;
  if (inc->phases) {  /* (statistics: a step over 5 ms) */
    double us = nowus() - t0;
    if (us > 5000)
      fprintf(stderr, "moho64 gc step: %.0fus units %lu budget %lu state %d->%d point %d urgent %d cycle-ended %d\n",
              us, (unsigned long)done, (unsigned long)budget, st0, inc->state, point, urgent ? 1 : behind ? 2 : 0,
              inc->cycles != cyc0);
  }
  if (worked && lua_gpg_prof_gc) lua_gpg_prof_gc(L, 1);
}

/* lua_setgcthreshold (collectgarbage) and lua_gpg_gcdue in an incremental state: the cycle is finished now / at the
** next step */
void luaC_incfull (lua_State *L) {
  finishcycle(L, G(L));
  G(L)->GCthreshold = MAX_LUMEM;
}

void luaC_incdue (lua_State *L) { INC(L)->finishnow = 1; }

/* moho64: whether `objects' more new objects leave luaC_newmark's emergency off (it sets the threshold to 0 at the
** object that reaches the ceiling, or, while loading, twice the estimate): lapi.c lua_gpg_nocollect */
int luaC_incroom (lua_State *L, lu_mem objects) {
  GCInc *inc = INC(L);
  return inc->nobjects + objects < inc->ceiling && !(inc->loading && inc->nobjects + objects >= 2 * inc->estimate);
}

/* luaC_checkGC fired in an incremental state: the emergency (the object ceiling, luaC_newmark) */
void luaC_incemergency (lua_State *L) {
  global_State *g = G(L);
  if (lua_gpg_prof_gc) lua_gpg_prof_gc(L, 0);
  finishcycle(L, g);
  g->GCthreshold = MAX_LUMEM;
  if (g->inc->nobjects >= g->inc->ceiling) g->inc->ceiling = g->inc->nobjects * 2;  /* (not again at once) */
  if (lua_gpg_prof_gc) lua_gpg_prof_gc(L, 1);
}

/* lua_close: back to lgc.c's marks, so that its closing code (separate udata, call __gc, sweep all) runs as ever */
void luaC_incleave (lua_State *L) {
  global_State *g = G(L);
  GCObject *o;
  int i;
  if (!g->inc) return;
  for (o = g->rootgc; o; o = o->gch.next) o->gch.marked = 0;
  for (o = g->rootudata; o; o = o->gch.next) o->gch.marked = cast(lu_byte, (o->gch.marked & FINALIZED) ? 0 : (1<<1));
  for (i = 0; i < g->strt.size; i++)
    for (o = g->strt.hash[i]; o; o = o->gch.next) o->gch.marked = cast(lu_byte, (o->gch.marked & FIXED) ? CLASSICFIX : 0);
  g->mainthread->marked = 0;
  vreport(g->inc);
  wl_report(g->inc);
  if (g->inc->wln) wl_clear(g->inc);
  free(g->inc->wl);
  free(g->inc->weakv);
  free(g->inc->wres);
  free(g->inc->waiting);
  free(g->inc->vlist);
  free(g->inc);
  g->inc = NULL;
}

void luaC_incfree (lua_State *L) {
  if (G(L)->inc) {
    vreport(G(L)->inc);
    wl_report(G(L)->inc);
    {  /* (the tables may be freed by now: only the logs) */
      size_t k;
      for (k = 0; k < G(L)->inc->wlcap; k++) if (G(L)->inc->wl[k].t) free(G(L)->inc->wl[k].idx);
    }
    free(G(L)->inc->wl);
    free(G(L)->inc->weakv); free(G(L)->inc->wres); free(G(L)->inc->waiting); free(G(L)->inc->vlist); free(G(L)->inc);
  }
  G(L)->inc = NULL;
}

/* a string found in the string table while dead (swept later this cycle) is alive again (lstring.c) */
void luaC_increvive (lua_State *L, GCObject *o) {
  global_State *g = G(L);
  if (isdead(g, o)) makewhite(g, o);
}

int luaC_incsweepingstrings (lua_State *L) { return G(L)->inc && G(L)->inc->state == GCSsweepstring; }

LUA_API void lua_gpg_gcstats (lua_State *L, lua_GCStats *s) {
  GCInc *inc = G(L)->inc;
  memset(s, 0, sizeof *s);
  if (!inc) return;
  s->incremental = 1;
  s->state = inc->state;
  s->objects = inc->nobjects;
  s->estimate = inc->estimate;
  s->cycles = inc->cycles;
  s->lastunits = inc->lastunits;
  s->maxunits = inc->maxunits;
  s->lastatomic = inc->lastatomic;
  s->maxatomic = inc->maxatomic;
  s->verifyfails = inc->verifyfails;
  s->lastregray = inc->lastregray;
  s->maxregray = inc->maxregray;
  s->lastrebacks = inc->lastrebacks;
  s->maxrebacks = inc->maxrebacks;
}
