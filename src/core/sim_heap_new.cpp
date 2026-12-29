// The Lua states' way into the game's own block of memory (core/sim_heap.h; third_party/lua/lmem.c).
#include "core/sim_heap.h"

extern "C" {
#include "lua.h"
#include "lobject.h"
#include "lmem.h"
}

namespace moho::simheap {
static_assert(LUA_BLOCK_BASE == kBase && LUA_BLOCK_SIZE == kReserve);

void HookLua() {
  lua_gpg_block_realloc = [](void* p, size_t n) { return Realloc(tl_luaHeap, p, n); };
  lua_gpg_block_free = [](void* p) { Free(tl_luaHeap, p); };
  lua_gpg_block_wanted = [] { return tl_heap >= 0 ? 1 : 0; };
}

}  // namespace moho::simheap
