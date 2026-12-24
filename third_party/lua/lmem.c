/*
** $Id: lmem.c,v 1.60 2002/11/21 14:14:42 roberto Exp roberto $
** Interface to Memory Manager
** See Copyright Notice in lua.h
*/


#include <stdlib.h>
#include <string.h>

#define lmem_c

#include "lua.h"

#include "ldebug.h"
#include "ldo.h"
#include "lmem.h"
#include "lobject.h"
#include "lstate.h"



/*
** definition for realloc function. It must assure that l_realloc(NULL,
** 0, x) allocates a new block (ANSI C assures that). (`os' is the old
** block size; some allocators may use that.)
*/
#ifdef MOHO64_MIMALLOC
#include <mimalloc.h>
#define l_realloc(b,os,s)	mi_realloc(b,s)
#define l_free(b,os)	mi_free(b)
#endif

#ifndef l_realloc
#define l_realloc(b,os,s)	realloc(b,s)
#endif

/*
** definition for free function. (`os' is the old block size; some
** allocators may use that.)
*/
#ifndef l_free
#define l_free(b,os)	free(b)
#endif


/*
** MOHO64: a state made while the host works in the game's own block of memory (src/core/sim_heap.h) takes all its
** memory there. The host sets the three functions; without them nothing changes. LUA_BLOCK_BASE and LUA_BLOCK_SIZE
** are simheap::kBase and kReserve (src/core/sim_heap_new.cpp checks that).
*/
int (*lua_gpg_block_wanted) (void) = NULL;  /* a new state goes there now */
void *(*lua_gpg_block_realloc) (void *block, size_t size) = NULL;
void (*lua_gpg_block_free) (void *block) = NULL;
#define inblock(p)	((unsigned long long)(size_t)(p) - LUA_BLOCK_BASE < LUA_BLOCK_SIZE)


void *luaM_outrealloc (void *p, size_t size) {
  if (p ? inblock(p) : (lua_gpg_block_wanted && lua_gpg_block_wanted())) return lua_gpg_block_realloc(p, size);
  return realloc(p, size);
}

/* (a new list lies where `near_' does: the collector's lists beside its record, whichever thread's scope is open) */
void *luaM_nearrealloc (const void *near_, void *p, size_t size) {
  if (inblock(p ? p : near_)) return lua_gpg_block_realloc(p, size);
  return realloc(p, size);
}

void *luaM_outcalloc (size_t n, size_t size) {
  void *p = luaM_outrealloc(NULL, n * size);
  if (p) memset(p, 0, n * size);
  return p;
}

void luaM_outfree (void *p) {
  if (p && inblock(p)) lua_gpg_block_free(p);
  else free(p);
}


#define MINSIZEARRAY	4


void *luaM_growaux (lua_State *L, void *block, int *size, int size_elems,
                    int limit, const char *errormsg) {
  void *newblock;
  int newsize = (*size)*2;
  if (newsize < MINSIZEARRAY)
    newsize = MINSIZEARRAY;  /* minimum size */
  else if (*size >= limit/2) {  /* cannot double it? */
    if (*size < limit - MINSIZEARRAY)  /* try something smaller... */
      newsize = limit;  /* still have at least MINSIZEARRAY free places */
    else luaG_runerror(L, errormsg);
  }
  newblock = luaM_realloc(L, block,
                          cast(lu_mem, *size)*cast(lu_mem, size_elems),
                          cast(lu_mem, newsize)*cast(lu_mem, size_elems));
  *size = newsize;  /* update only when everything else is OK */
  return newblock;
}


/*
** generic allocation routine.
*/
void *luaM_realloc (lua_State *L, void *block, lu_mem oldsize, lu_mem size) {
  lua_assert((oldsize == 0) == (block == NULL));
  if (size == 0) {
    if (block != NULL) {
      if (inblock(block)) lua_gpg_block_free(block);
      else l_free(block, oldsize);
      block = NULL;
    }
    else return NULL;  /* avoid `nblocks' computations when oldsize==size==0 */
  }
  else if (size >= MAX_SIZET)
    luaG_runerror(L, "memory allocation error: block too big");
  else {
    if (block ? inblock(block) : L ? inblock(L) : (lua_gpg_block_wanted && lua_gpg_block_wanted()))
      block = lua_gpg_block_realloc(block, size);
    else block = l_realloc(block, oldsize, size);
    if (block == NULL) {
      if (L)
        luaD_throw(L, LUA_ERRMEM);
      else return NULL;  /* error before creating state! */
    }
  }
  if (L) {
    lua_assert(G(L) != NULL && G(L)->nblocks > 0);
    G(L)->nblocks -= oldsize;
    G(L)->nblocks += size;
  }
  return block;
}

