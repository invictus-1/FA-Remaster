#!/bin/sh
# The headless simulation without CMake or Zig, for Linux and macOS with g++ or clang++. Output: build-sh/moho64
# The same sources and flags as CMakeLists.txt and tools/build_zig.py. On Windows use py tools/build_zig.py.
# Another compiler: CC=clang CXX=clang++ ./build.sh      fewer files at once: JOBS=4 ./build.sh
set -e
cd "$(dirname "$0")"
CC=${CC:-cc}; CXX=${CXX:-c++}; OUT=build-sh
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}
rm -rf "$OUT/obj"
mkdir -p "$OUT/obj"

# No contraction and no fast-math: the simulation gives the same bits on every compiler.
case "$(uname -m)" in x86_64|amd64) ARCH=${ARCH--march=x86-64-v2} ;; esac
COMMON="-O2 -ffp-contract=off -fno-fast-math $ARCH"
LIB="-std=gnu99 -w -Ithird_party/lua -Ithird_party/zlib -Ithird_party/mimalloc/include"
CPP="-std=c++20 -Isrc -Iui -Ithird_party/lua -Ithird_party/zlib -Ithird_party/mimalloc/include"

compile() { echo "$1|$2|$OUT/obj/$(echo "$2" | tr '/' '_').o"; }
{
  compile "$CC $COMMON $LIB -DMI_SECURE=0 -DMI_STAT=0 -DMI_DEBUG=0 -DNDEBUG" third_party/mimalloc/src/static.c
  for f in third_party/lua/*.c; do compile "$CC $COMMON $LIB -DMOHO64_MIMALLOC=1" "$f"; done
  for n in adler32 crc32 deflate inffast inflate inftrees trees zutil; do compile "$CC $COMMON $LIB" "third_party/zlib/$n.c"; done
  for f in src/core/*.cpp src/script/*.cpp src/sim/*.cpp src/ai/*.cpp src/app/main.cpp; do compile "$CXX $COMMON $CPP" "$f"; done
  compile "$CXX $COMMON $CPP -DMOHO64_MIMALLOC=1" src/app/new_delete.cpp
  # (on macOS: the operators are src/app/new_delete_macos.cpp's, with the C runtime's heap, and a program starts once
  # more with its code at its linked addresses, as a saved game needs)
  case "$(uname -s)" in Darwin) for n in new_delete_macos start_macos; do compile "$CXX $COMMON $CPP" "src/app/$n.cpp"; done ;; esac
  for n in socket message connector_tcp connector_udp beat_exchange_net; do compile "$CXX $COMMON $CPP" "ui/net/$n.cpp"; done
} > "$OUT/obj/list"

echo "compiling $(wc -l < "$OUT/obj/list" | tr -d ' ') files, $JOBS at a time"
tr '\n' '\0' < "$OUT/obj/list" | xargs -0 -n 1 -P "$JOBS" sh -c '
  IFS="|" read -r how src obj <<LINE
$0
LINE
  $how -c "$src" -o "$obj" || { echo "FAILED: $src" >&2; exit 255; }'

# Linux: at a fixed address (not PIE, which g++ makes by default there). A saved game holds addresses inside the program.
case "$(uname -s)" in Linux) PIE=-no-pie ;; *) PIE= ;; esac
$CXX $PIE -o "$OUT/moho64" "$OUT"/obj/*.o -lm -lpthread
# M28's variant as the game runs it (its constants folded in), beside the program, as tools/build_zig.py writes it.
# (A copy that cannot be renewed stops the build: an old one would play the old AI without a word.)
if command -v python3 >/dev/null 2>&1; then python3 tools/lean_mod.py mods/m28-variant "$OUT/mods/m28-variant"
elif [ -d "$OUT/mods/m28-variant" ]; then echo "python3 is needed to renew $OUT/mods/m28-variant" >&2; exit 1
else echo "no lean copy of mods/m28-variant: python3 is not installed (the game takes the variant's source)"; fi
echo "built $OUT/moho64"
