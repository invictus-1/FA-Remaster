#!/bin/sh
# Builds and runs ui/tests/find_game_test.cpp on Linux, with the objects ./build.sh left in build-sh/obj. The home folders
# it makes up lie in a new folder below $TMPDIR (/tmp) and go again at the end.
set -e
cd "$(dirname "$0")/../.."
[ -f build-sh/obj/src_core_hostfs.cpp.o ] || { echo "run ./build.sh first"; exit 2; }
T=$(mktemp -d "${TMPDIR:-/tmp}/find_game.XXXXXX"); trap 'rm -rf "$T"' EXIT
mkdir "$T/homes"
${CXX:-c++} -std=c++20 -Wall -Wextra -Isrc -Iui ui/tests/find_game_test.cpp ui/app/find_game.cpp \
  $(ls build-sh/obj/*.o | grep -v src_app_main.cpp.o) \
  -o "$T/test" -lm -lpthread
"$T/test" "$T/homes"
