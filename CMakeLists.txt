cmake_minimum_required(VERSION 3.20)
project(moho64 C CXX)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  message(FATAL_ERROR "Visual Studio's compiler cannot build this code (it uses GCC's and Clang's built-in functions). "
    "On Windows use:  py -m pip install ziglang==0.16.0  and then  py tools/build_zig.py  (README.md, Build)")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Floating point: no FMA contraction or fast-math anywhere - the sim must give the same bits on
# every compiler and CPU (replays, multiplayer).
if(NOT MSVC)
  add_compile_options(-ffp-contract=off -fno-fast-math)
endif()

# Link-time optimisation (the Lua VM's table and call functions get inlined across files).
option(MOHO64_LTO "Link-time optimisation" OFF)
if(MOHO64_LTO)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
endif()

# mimalloc (MIT, microsoft/mimalloc v2.1.7): the Lua heap's allocator - scripts allocate a lot
# of small tables and strings, and mimalloc is much faster at that than the C runtime's malloc.
option(MOHO64_MIMALLOC "Use mimalloc for the Lua heap" ON)
if(MOHO64_MIMALLOC)
  add_library(mimalloc STATIC third_party/mimalloc/src/static.c)
  target_include_directories(mimalloc PUBLIC third_party/mimalloc/include)
  target_compile_definitions(mimalloc PRIVATE MI_SECURE=0 MI_STAT=0 MI_DEBUG=0 NDEBUG)
  if(NOT MSVC)
    target_compile_options(mimalloc PRIVATE -w)
  endif()
endif()

# GPG-dialect Lua 5.0 (see docs/lua-dialect.md)
file(GLOB LUA_SOURCES third_party/lua/*.c)
add_library(gpglua STATIC ${LUA_SOURCES})
target_include_directories(gpglua PUBLIC third_party/lua)
if(MOHO64_MIMALLOC)
  target_link_libraries(gpglua PUBLIC mimalloc)
  target_compile_definitions(gpglua PRIVATE MOHO64_MIMALLOC=1)
endif()
if(NOT MSVC)
  target_compile_options(gpglua PRIVATE -w)
endif()

add_library(zlibinflate STATIC
  third_party/zlib/adler32.c third_party/zlib/crc32.c third_party/zlib/deflate.c third_party/zlib/inffast.c
  third_party/zlib/inflate.c third_party/zlib/inftrees.c third_party/zlib/trees.c third_party/zlib/zutil.c)
target_include_directories(zlibinflate PUBLIC third_party/zlib)
if(NOT MSVC)
  target_compile_options(zlibinflate PRIVATE -w)
endif()

# The profiler build (docs/profiling.md): Tracy 0.14.1's client (third_party/tracy, BSD 3-clause, unchanged) and the
# marks of src/core/trace.h compiled in. OFF by default: without it no line of Tracy is built and every mark is
# empty. The settings are the same for every file of the program (tools/build_zig.py TRACY_DEFINES).
option(MOHO64_TRACY "Build with the Tracy profiler's client (docs/profiling.md)" OFF)
if(MOHO64_TRACY)
  add_compile_definitions(TRACY_ENABLE TRACY_ON_DEMAND TRACY_ONLY_LOCALHOST TRACY_NO_CRASH_HANDLER)
  add_library(tracyclient STATIC third_party/tracy/TracyClient.cpp)
  target_include_directories(tracyclient PUBLIC third_party/tracy)
  if(NOT MSVC)
    target_compile_options(tracyclient PRIVATE -w)
  endif()
  if(WIN32)
    target_link_libraries(tracyclient PUBLIC ws2_32 dbghelp advapi32 user32 secur32)
  else()
    find_package(Threads REQUIRED)
    target_link_libraries(tracyclient PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
  endif()
endif()

add_library(mohocore STATIC
  src/core/log.cpp src/core/record_file.cpp src/core/sim_heap.cpp src/core/sim_heap_new.cpp src/core/sim_heap_audit.cpp src/core/pack.cpp src/core/profile.cpp src/core/trace.cpp src/core/workers.cpp src/core/placement.cpp src/core/speculate.cpp src/core/crash.cpp src/core/build_stamp.cpp src/core/hostfs.cpp src/core/zip.cpp src/core/vfs.cpp
  src/script/script_state.cpp src/script/crash_lua.cpp src/script/core_bindings.cpp src/script/fastlib.cpp src/script/fastlib_reclaim.cpp src/script/mods.cpp
  src/script/threads.cpp src/script/script_handle.cpp src/script/mount.cpp src/sim/script_object.cpp src/sim/blueprints.cpp src/sim/replay.cpp
  src/sim/terrain.cpp src/sim/sim.cpp src/sim/think.cpp src/sim/saved_game.cpp src/sim/map_overlay.cpp src/sim/scmap_file.cpp src/sim/new_map.cpp src/sim/map_check.cpp src/sim/entities.cpp src/sim/effects.cpp src/sim/effect_aliases.cpp src/sim/bp_reflect.cpp
  src/sim/bp_derived.cpp src/sim/skeleton.cpp src/sim/motion.cpp src/sim/air.cpp src/sim/transport.cpp src/sim/navigation.cpp src/sim/hpath.cpp src/sim/landnav.cpp src/sim/formation.cpp
  src/sim/steering.cpp
  src/sim/describe.cpp
  src/sim/entity_grid.cpp
  src/sim/write_trap.cpp
  src/sim/prop_motor.cpp
  src/sim/ai_threat.cpp
  src/sim/ai_brain.cpp
  src/sim/commands.cpp src/sim/economy.cpp src/sim/build.cpp src/sim/collision.cpp
  src/sim/combat.cpp src/sim/damage.cpp src/sim/projectile.cpp src/sim/anim.cpp src/sim/intel.cpp src/sim/recorder.cpp src/sim/fingerprint.cpp src/sim/view_print.cpp src/sim/events.cpp
  src/sim/script_bits.cpp src/sim/command_stream.cpp src/sim/session.cpp src/sim/sim_view.cpp src/sim/sim_snapshot.cpp src/sim/command_writer.cpp src/sim/lockstep.cpp src/sim/ai_personality.cpp src/sim/ai_platoon.cpp
  src/sim/ai_build.cpp src/sim/moments.cpp src/sim/army_stats.cpp
  src/ai/map_analysis.cpp src/ai/scripts.cpp src/ai/unit_index.cpp)
target_include_directories(mohocore PUBLIC src)
target_link_libraries(mohocore PUBLIC gpglua zlibinflate)
if(MOHO64_TRACY)
  target_link_libraries(mohocore PUBLIC tracyclient)
endif()

# The interface's network transport (ui/net/, no interface dependencies): moho64 --net plays a network game between
# two copies (sim/lockstep.h) over it.
add_library(mohonet STATIC
  ui/net/socket.cpp ui/net/message.cpp ui/net/connector_tcp.cpp ui/net/connector_udp.cpp ui/net/beat_exchange_net.cpp)
target_include_directories(mohonet PUBLIC ui)
target_link_libraries(mohonet PUBLIC mohocore)
if(WIN32)
  target_link_libraries(mohonet PUBLIC ws2_32)
else()
  find_package(Threads REQUIRED)
  target_link_libraries(mohonet PUBLIC Threads::Threads)
endif()

add_executable(moho64 src/app/main.cpp src/app/new_delete.cpp)
target_link_libraries(moho64 PRIVATE mohocore mohonet)
if(MOHO64_MIMALLOC)
  # the program's own new and delete on mimalloc (src/app/new_delete.cpp; this program only)
  target_link_libraries(moho64 PRIVATE mimalloc)
  set_source_files_properties(src/app/new_delete.cpp PROPERTIES COMPILE_DEFINITIONS MOHO64_MIMALLOC=1)
endif()
if(APPLE)  # (on macOS: the operators are src/app/new_delete_macos.cpp's, with the C runtime's heap, and a program starts once more with its code at its linked addresses, as a saved game needs)
  target_sources(moho64 PRIVATE src/app/new_delete_macos.cpp src/app/start_macos.cpp)
endif()
if(WIN32)
  target_link_libraries(moho64 PRIVATE shell32)
  # file names in UTF-8 whatever the PC's code page (Windows 10 1903 and later)
  if(MSVC)
    target_sources(moho64 PRIVATE src/app/utf8.manifest)
  else()
    target_sources(moho64 PRIVATE src/app/utf8.rc)
  endif()
endif()
if(MINGW)
  target_link_options(moho64 PRIVATE -static)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")  # at a fixed address: a saved game needs it, as on Windows below
  target_link_options(moho64 PRIVATE -no-pie)
endif()
if(WIN32)  # the program always loads at its own address: a saved game needs it (tools/fixed_base.py)
  if(MSVC)
    target_link_options(moho64 PRIVATE /DYNAMICBASE:NO)
  else()
    include(CheckLinkerFlag)
    check_linker_flag(CXX "-Wl,--disable-dynamicbase" MOHO64_HAS_FIXED_BASE)
    if(MOHO64_HAS_FIXED_BASE)
      target_link_options(moho64 PRIVATE -Wl,--disable-dynamicbase)
    endif()
  endif()
endif()

add_executable(slot_sort_test tests/slot_sort_test.cpp)
target_include_directories(slot_sort_test PRIVATE src)

add_executable(dialect_test tests/dialect_test.cpp)
target_include_directories(dialect_test PRIVATE src)
# (gpglua's lapi.c calls moho::ObjectCount, which is in mohocore)
target_link_libraries(dialect_test PRIVATE gpglua mohocore)
