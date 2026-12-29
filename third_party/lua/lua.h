/*
** $Id: lua.h,v 1.174 2003/02/27 11:52:30 roberto Exp roberto $
** Lua - An Extensible Extension Language
** Tecgraf: Computer Graphics Technology Group, PUC-Rio, Brazil
** http://www.lua.org	mailto:info@lua.org
** See Copyright Notice at the end of this file
*/


#ifndef lua_h
#define lua_h

#include <stdarg.h>
#include <stddef.h>


#define LUA_VERSION	"Lua 5.0"
#define LUA_COPYRIGHT	"Copyright (C) 1994-2003 Tecgraf, PUC-Rio"
#define LUA_AUTHORS 	"R. Ierusalimschy, L. H. de Figueiredo & W. Celes"



/* option for multiple returns in `lua_pcall' and `lua_call' */
#define LUA_MULTRET	(-1)


/*
** pseudo-indices
*/
#define LUA_REGISTRYINDEX	(-10000)
#define LUA_GLOBALSINDEX	(-10001)
#define lua_upvalueindex(i)	(LUA_GLOBALSINDEX-(i))


/* error codes for `lua_load' and `lua_pcall' */
#define LUA_ERRRUN	1
#define LUA_ERRFILE	2
#define LUA_ERRSYNTAX	3
#define LUA_ERRMEM	4
#define LUA_ERRERR	5


typedef struct lua_State lua_State;

typedef int (*lua_CFunction) (lua_State *L);


/*
** functions that read/write blocks when loading/dumping Lua chunks
*/
typedef const char * (*lua_Chunkreader) (lua_State *L, void *ud, size_t *sz);

typedef int (*lua_Chunkwriter) (lua_State *L, const void* p,
                                size_t sz, void* ud);


/*
** basic types
*/
#define LUA_TNONE	(-1)

#define LUA_TNIL	0
#define LUA_TBOOLEAN	1
#define LUA_TLIGHTUSERDATA	2
#define LUA_TNUMBER	3
#define LUA_TSTRING	4
#define LUA_TTABLE	5
#define LUA_TFUNCTION	6
#define LUA_TUSERDATA	7
#define LUA_TTHREAD	8


/* minimum Lua stack available to a C function */
#define LUA_MINSTACK	20


/*
** generic extra include file
*/
#ifdef LUA_USER_H
#include LUA_USER_H
#endif

/* GPG dialect: Lua numbers are single precision floats */
#define LUA_NUMBER	float
#define LUA_NUMBER_SCAN		"%f"


/* type of numbers in Lua */
#ifndef LUA_NUMBER
typedef double lua_Number;
#else
typedef LUA_NUMBER lua_Number;
#endif


/* mark for all API functions */
#ifndef LUA_API
#define LUA_API		extern
#endif


/*
** state manipulation
*/
LUA_API lua_State *lua_open (void);
LUA_API void       lua_close (lua_State *L);
LUA_API lua_State *lua_newthread (lua_State *L);

LUA_API lua_CFunction lua_atpanic (lua_State *L, lua_CFunction panicf);


/*
** basic stack manipulation
*/
LUA_API int   lua_gettop (lua_State *L);
LUA_API void  lua_settop (lua_State *L, int idx);
LUA_API void  lua_pushvalue (lua_State *L, int idx);
LUA_API void  lua_remove (lua_State *L, int idx);
LUA_API void  lua_insert (lua_State *L, int idx);
LUA_API void  lua_replace (lua_State *L, int idx);
LUA_API int   lua_checkstack (lua_State *L, int sz);

LUA_API void  lua_xmove (lua_State *from, lua_State *to, int n);


/*
** access functions (stack -> C)
*/

LUA_API int             lua_isnumber (lua_State *L, int idx);
LUA_API int             lua_isstring (lua_State *L, int idx);
LUA_API int             lua_iscfunction (lua_State *L, int idx);
LUA_API int             lua_isuserdata (lua_State *L, int idx);
LUA_API int             lua_type (lua_State *L, int idx);
LUA_API const char     *lua_typename (lua_State *L, int tp);

LUA_API int            lua_equal (lua_State *L, int idx1, int idx2);
LUA_API int            lua_rawequal (lua_State *L, int idx1, int idx2);
LUA_API int            lua_lessthan (lua_State *L, int idx1, int idx2);

LUA_API lua_Number      lua_tonumber (lua_State *L, int idx);
LUA_API int             lua_toboolean (lua_State *L, int idx);
LUA_API const char     *lua_tostring (lua_State *L, int idx);
LUA_API size_t          lua_strlen (lua_State *L, int idx);
LUA_API lua_CFunction   lua_tocfunction (lua_State *L, int idx);
LUA_API void	       *lua_touserdata (lua_State *L, int idx);
LUA_API lua_State      *lua_tothread (lua_State *L, int idx);
LUA_API const void     *lua_topointer (lua_State *L, int idx);


/*
** push functions (C -> stack)
*/
LUA_API void  lua_pushnil (lua_State *L);
LUA_API void  lua_pushnumber (lua_State *L, lua_Number n);
LUA_API void  lua_pushlstring (lua_State *L, const char *s, size_t l);
LUA_API void  lua_pushstring (lua_State *L, const char *s);
LUA_API const char *lua_pushvfstring (lua_State *L, const char *fmt,
                                                    va_list argp);
LUA_API const char *lua_pushfstring (lua_State *L, const char *fmt, ...);
LUA_API void  lua_pushcclosure (lua_State *L, lua_CFunction fn, int n);
LUA_API void  lua_pushboolean (lua_State *L, int b);
LUA_API void  lua_pushlightuserdata (lua_State *L, void *p);


/*
** get functions (Lua -> stack)
*/
LUA_API void  lua_gettable (lua_State *L, int idx);
LUA_API void  lua_rawget (lua_State *L, int idx);
LUA_API void  lua_rawgeti (lua_State *L, int idx, int n);
LUA_API void  lua_gpg_rawgetstr (lua_State *L, int idx, const char *k);  /* moho64: makes and collects nothing */
LUA_API int   lua_gpg_pushfound (lua_State *L, const char *s, size_t len);  /* moho64: 0 when the state has no such string */
LUA_API void  lua_gpg_task_allow (lua_State *own, lua_State *peek);  /* moho64: this thread's task may use these (NULL: none) */
/* moho64: lua_gettable in a protected call of its own, for host code outside any lua_pcall (lapi.c). 0: the key
** is replaced by the value, as lua_gettable leaves it; else the error's code, the key replaced by its message. */
LUA_API int   lua_gpg_pgettable (lua_State *L, int idx);
/* moho64: 1 when the running C function's Lua caller drops its results (a call made as a statement; lapi.c) */
LUA_API int   lua_gpg_resultsdropped (lua_State *L);
/* moho64: the collector's check that lua_pushstring makes (luaC_checkGC), alone: for a binding that no longer pushes
** a string but must keep the collector's moments where they were. */
LUA_API void  lua_gpg_checkgc (lua_State *L);
/* moho64: t[1], t[2], t[3] = a, b, c (raw), as three lua_pushnumber + lua_rawseti would (the same luaH_setnum, the
** table's write barrier). */
LUA_API void  lua_gpg_setnum3 (lua_State *L, int idx, lua_Number a, lua_Number b, lua_Number c);
/* moho64 (lapi.c, each with its exact terms there): the largest positive numeric key holding a value (a lua_next walk's
** answer); what lua_rawgeti(L, idx, n) would push, read in place (type, a string's text, a table's _c_object block);
** dst[k] = src[ix[k-1]] for k = 1..n into a new table's array part made at once; a new table's array part for n
** stores made at once; whether no collector check can fire while a binding makes so much; a text's string hash. */
LUA_API lua_Number lua_gpg_maxnumkey (lua_State *L, int idx);
LUA_API int   lua_gpg_peeki (lua_State *L, int idx, int n, const char **s, size_t *len, void **box);
LUA_API void  lua_gpg_copyi (lua_State *L, int dst, int src, const int *ix, int n);
LUA_API void  lua_gpg_arrayfor (lua_State *L, int idx, int n);
LUA_API int   lua_gpg_nocollect (lua_State *L, int tables, int slots, int nodes, int strings, size_t chars);
LUA_API unsigned int lua_gpg_strhash (const char *s, size_t len);
/* moho64: luaL_getn / luaL_setn on the table itself, with the same steps (lapi.c; -2 / 0: the sizes table is
** missing, lauxlib makes it). */
LUA_API int   lua_gpg_getn (lua_State *L, int idx, int sizesref);
LUA_API int   lua_gpg_setn (lua_State *L, int idx, int n, int sizesref);
/* moho64 extensions: per-state host pointers (O(1), no registry lookup) and a raw get of the
** table field "_c_object" with the pre-interned key (engine objects' handles). */
LUA_API void *lua_getextra (lua_State *L, int i);
LUA_API void  lua_setextra (lua_State *L, int i, void *p);
LUA_API void  lua_rawgetcobject (lua_State *L, int idx);  /* (nil where the field is no engine object's box) */
LUA_API size_t lua_gpg_udatasize (lua_State *L, int idx);
LUA_API void  lua_pushcobjectkey (lua_State *L);
LUA_API void  lua_newtablesized (lua_State *L, int narray, int lnhash);
LUA_API void  lua_newtable (lua_State *L);
LUA_API void *lua_newuserdata (lua_State *L, size_t sz);
LUA_API int   lua_getmetatable (lua_State *L, int objindex);
LUA_API void  lua_getdefaultmetatable (lua_State *L, int type);  /* GPG */
LUA_API void  lua_setdefaultmetatable (lua_State *L, int type);  /* GPG */
LUA_API void  lua_getfenv (lua_State *L, int idx);


/*
** set functions (stack -> Lua)
*/
LUA_API void  lua_settable (lua_State *L, int idx);
LUA_API void  lua_rawset (lua_State *L, int idx);
LUA_API void  lua_rawseti (lua_State *L, int idx, int n);
LUA_API int   lua_setmetatable (lua_State *L, int objindex);
LUA_API int   lua_setfenv (lua_State *L, int idx);


/*
** `load' and `call' functions (load and run Lua code)
*/
LUA_API void  lua_call (lua_State *L, int nargs, int nresults);
LUA_API int   lua_pcall (lua_State *L, int nargs, int nresults, int errfunc);
LUA_API int lua_cpcall (lua_State *L, lua_CFunction func, void *ud);
LUA_API int   lua_load (lua_State *L, lua_Chunkreader reader, void *dt,
                        const char *chunkname);

LUA_API int lua_dump (lua_State *L, lua_Chunkwriter writer, void *data);


/*
** coroutine functions
*/
LUA_API int  lua_yield (lua_State *L, int nresults);
LUA_API int  lua_resume (lua_State *L, int narg);
/* moho64: asks the memory for what resuming the suspended coroutine L will read: a hint, it changes nothing. Four steps,
** each of which reads only what the one before it asked for: 3 the state, 2 the call infos, 1 the frames, 0 the tables
** in the frames' first slots. */
LUA_API void lua_resumeahead (lua_State *L, int step);

/*
** garbage-collection functions
*/
LUA_API int   lua_getgcthreshold (lua_State *L);
LUA_API int   lua_getgccount (lua_State *L);
LUA_API unsigned int lua_getnextserial (lua_State *L);  /* moho64: objects with a serial made so far */
/* moho64: after a saved state was read back: its file objects that held the saving process's stdin, stdout and stderr
** (was[0..2]) hold this one's; any other open file is closed (its FILE is gone). Makes no object. */
LUA_API void  lua_gpg_refiles (lua_State *L, void *const *was);
LUA_API void  lua_gpg_skipserials (lua_State *L, unsigned int n);  /* moho64: n serials taken without objects */
LUA_API void  lua_gpg_gcbytes (lua_State *L, size_t *inuse, size_t *threshold);  /* moho64: only reads */
/* moho64 (lgcinc.c): the state's collector, chosen once right after lua_open: 0 classic (the default), 1 incremental.
** Returns 1 if the state now runs that collector. lua_gpg_gcstep: the collector's work at the end of a beat (the
** original's AdvanceBeat step 19): a classic state collects fully when `point' is set (the game tick is a multiple of
** 70); an incremental state takes its step, and its atomic step only when `point' is set. */
LUA_API int   lua_gpg_setgcmode (lua_State *L, int mode);
/* moho64 (lgcinc.c): the host's worker pool for the incremental collector's atomic step. The weak tables' mode check and
** clearing run as f(host, stage, n, grain, task, ctx), which must call task(ctx, lo, hi) over [0, n) in pieces, on any
** threads, and return when all are done; the tasks read and write only the collector's objects (no API call). Used
** when a cycle has `minweak' weak tables or more; f NULL: everything on the calling thread. No effect on a classic
** state. The result is the same either way (each table is cleared alone; a string kept is marked with atomic ops). */
typedef void (*lua_GpgTask) (void *ctx, size_t lo, size_t hi);
typedef void (*lua_GpgParFor) (void *host, const char *stage, size_t n, size_t grain, lua_GpgTask task, void *ctx);
LUA_API void  lua_gpg_setparfor (lua_State *L, lua_GpgParFor f, void *host, size_t minweak);
LUA_API void  lua_gpg_gcstep (lua_State *L, int point);
/* moho64: reading a table without a call per entry (the engine's helpers, script/fastlib_reclaim.cpp).
** lua_gpg_tablepairs: the table at idx's entries with a non-nil value (array part, then the hash part, each in slot
** order: lua_next's), up to cap of them into out (an object's address in k / v when collectable, else NULL; kt / vt
** its type); returns how many there are (more than cap: call again with room). Writes nothing.
** lua_gpg_tablestamp: the serial and the write stamp (lobject.h Table::wstamp) of a table given by its address
** (lua_topointer, or a v of lua_gpg_tablepairs); the table must be alive. Equal serial and stamp: the same table with
** the same contents. lua_gpg_strptr: a live string's text and length by its address (a k of lua_gpg_tablepairs).
** lua_gpg_pushgc: pushes the live table or string at that address (LUA_TTABLE / LUA_TSTRING). */
typedef struct lua_GpgPair { const void *k, *v; int kt, vt; } lua_GpgPair;
LUA_API int   lua_gpg_tablepairs (lua_State *L, int idx, lua_GpgPair *out, int cap);
LUA_API void  lua_gpg_tablestamp (const void *t, unsigned *serial, unsigned *stamp);
LUA_API const char *lua_gpg_strptr (const void *s, size_t *len);
LUA_API void  lua_gpg_pushgc (lua_State *L, const void *p, int type);
/* moho64: the incremental collector's counts (all 0 in a classic state). Units: objects traversed or swept. */
typedef struct lua_GCStats {
  int incremental, state;
  size_t objects, estimate, cycles, lastunits, maxunits, lastatomic, maxatomic, verifyfails;
  size_t lastregray, maxregray, lastrebacks, maxrebacks;  /* the atomic step's re-traversal of tables written since */
} lua_GCStats;
LUA_API void  lua_gpg_gcstats (lua_State *L, lua_GCStats *s);
LUA_API void  lua_gpg_gcdue (lua_State *L);  /* moho64: a check's tool (a collection due at the next check) */
LUA_API void  lua_setgcthreshold (lua_State *L, int newthreshold);

/*
** miscellaneous functions
*/

LUA_API const char *lua_version (void);

LUA_API int   lua_error (lua_State *L);

LUA_API int   lua_next (lua_State *L, int idx);

LUA_API void  lua_concat (lua_State *L, int n);



/* 
** ===============================================================
** some useful macros
** ===============================================================
*/

#define lua_boxpointer(L,u) \
	(*(void **)(lua_newuserdata(L, sizeof(void *))) = (u))

#define lua_unboxpointer(L,i)	(*(void **)(lua_touserdata(L, i)))

#define lua_pop(L,n)		lua_settop(L, -(n)-1)

#define lua_register(L,n,f) \
	(lua_pushstring(L, n), \
	 lua_pushcfunction(L, f), \
	 lua_settable(L, LUA_GLOBALSINDEX))

#define lua_pushcfunction(L,f)	lua_pushcclosure(L, f, 0)

#define lua_isfunction(L,n)	(lua_type(L,n) == LUA_TFUNCTION)
#define lua_istable(L,n)	(lua_type(L,n) == LUA_TTABLE)
#define lua_islightuserdata(L,n)	(lua_type(L,n) == LUA_TLIGHTUSERDATA)
#define lua_isnil(L,n)		(lua_type(L,n) == LUA_TNIL)
#define lua_isboolean(L,n)	(lua_type(L,n) == LUA_TBOOLEAN)
#define lua_isnone(L,n)		(lua_type(L,n) == LUA_TNONE)
#define lua_isnoneornil(L, n)	(lua_type(L,n) <= 0)

#define lua_pushliteral(L, s)	\
	lua_pushlstring(L, "" s, (sizeof(s)/sizeof(char))-1)



/*
** compatibility macros and functions
*/


LUA_API int lua_pushupvalues (lua_State *L);

#define lua_getregistry(L)	lua_pushvalue(L, LUA_REGISTRYINDEX)
#define lua_setglobal(L,s)	\
   (lua_pushstring(L, s), lua_insert(L, -2), lua_settable(L, LUA_GLOBALSINDEX))

#define lua_getglobal(L,s)	\
		(lua_pushstring(L, s), lua_gettable(L, LUA_GLOBALSINDEX))


/* compatibility with ref system */

/* pre-defined references */
#define LUA_NOREF	(-2)
#define LUA_REFNIL	(-1)

#define lua_ref(L,lock)	((lock) ? luaL_ref(L, LUA_REGISTRYINDEX) : \
      (lua_pushstring(L, "unlocked references are obsolete"), lua_error(L), 0))

#define lua_unref(L,ref)	luaL_unref(L, LUA_REGISTRYINDEX, (ref))

#define lua_getref(L,ref)	lua_rawgeti(L, LUA_REGISTRYINDEX, ref)



/*
** {======================================================================
** useful definitions for Lua kernel and libraries
** =======================================================================
*/

/* formats for Lua numbers */
#ifndef LUA_NUMBER_SCAN
#define LUA_NUMBER_SCAN		"%lf"
#endif

#ifndef LUA_NUMBER_FMT
#define LUA_NUMBER_FMT		"%.14g"
#endif

/* }====================================================================== */


/*
** {======================================================================
** Debug API
** =======================================================================
*/


/*
** Event codes
*/
#define LUA_HOOKCALL	0
#define LUA_HOOKRET	1
#define LUA_HOOKLINE	2
#define LUA_HOOKCOUNT	3
#define LUA_HOOKTAILRET 4


/*
** Event masks
*/
#define LUA_MASKCALL	(1 << LUA_HOOKCALL)
#define LUA_MASKRET	(1 << LUA_HOOKRET)
#define LUA_MASKLINE	(1 << LUA_HOOKLINE)
#define LUA_MASKCOUNT	(1 << LUA_HOOKCOUNT)

typedef struct lua_Debug lua_Debug;  /* activation record */

typedef void (*lua_Hook) (lua_State *L, lua_Debug *ar);


LUA_API int lua_getstack (lua_State *L, int level, lua_Debug *ar);
LUA_API int lua_getinfo (lua_State *L, const char *what, lua_Debug *ar);
LUA_API const char *lua_getlocal (lua_State *L, const lua_Debug *ar, int n);
LUA_API const char *lua_setlocal (lua_State *L, const lua_Debug *ar, int n);
LUA_API const char *lua_getupvalue (lua_State *L, int funcindex, int n);
LUA_API const char *lua_setupvalue (lua_State *L, int funcindex, int n);

LUA_API int lua_sethook (lua_State *L, lua_Hook func, int mask, int count);
LUA_API lua_Hook lua_gethook (lua_State *L);
LUA_API int lua_gethookmask (lua_State *L);
LUA_API int lua_gethookcount (lua_State *L);


#define LUA_IDSIZE	60

struct lua_Debug {
  int event;
  const char *name;	/* (n) */
  const char *namewhat;	/* (n) `global', `local', `field', `method' */
  const char *what;	/* (S) `Lua', `C', `main', `tail' */
  const char *source;	/* (S) */
  int currentline;	/* (l) */
  int nups;		/* (u) number of upvalues */
  int linedefined;	/* (S) */
  char short_src[LUA_IDSIZE]; /* (S) */
  /* private part */
  int i_ci;  /* active function */
};

/* }====================================================================== */


/******************************************************************************
* Copyright (C) 1994-2003 Tecgraf, PUC-Rio.  All rights reserved.
*
* Permission is hereby granted, free of charge, to any person obtaining
* a copy of this software and associated documentation files (the
* "Software"), to deal in the Software without restriction, including
* without limitation the rights to use, copy, modify, merge, publish,
* distribute, sublicense, and/or sell copies of the Software, and to
* permit persons to whom the Software is furnished to do so, subject to
* the following conditions:
*
* The above copyright notice and this permission notice shall be
* included in all copies or substantial portions of the Software.
*
* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
******************************************************************************/


#endif
