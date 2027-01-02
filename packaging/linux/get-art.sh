#!/bin/sh
# FA Remastered for Linux: gets our remastered maps and units into this folder. It says first what it would take, how much
# that is and from where, and asks. Every file is checked against its sum. Nothing of the game's or of FAF's is touched.
#
#   ./get-art.sh                  downloads them from this version's own release: nothing else is needed
#   ./get-art.sh --from <where>   packs you downloaded yourself: the folder with packs.json and the .fapack files;
#                                 or the address of another list (packs.json)
#   ./get-art.sh --list ...       only show what there is
#   ./get-art.sh --full ...       with the full textures (bigger)
#   ./get-art.sh --only a,b ...   only these packs, and what they need
#   ./get-art.sh --again ...      also what is here already (when --check found damaged files)
#   ./get-art.sh --yes ...        do not ask
#   ./get-art.sh --check          check every file that is here
# Stopped half way (Ctrl+C, no connection): start it again, and it goes on from there.
set -eu

self=$(readlink -f -- "$0" 2>/dev/null) || self=$0  # (started through a link)
here=$(CDPATH='' cd -- "$(dirname -- "$self")" && pwd -P)
fail() { printf 'get-art.sh: %s\n' "$*" >&2; exit 1; }

case ${1-} in -h | --help) sed -n '2,15s/^# \{0,1\}//p' "$0"; exit 0 ;; esac
[ "$(id -u)" != 0 ] || fail "run it as yourself, without sudo"
[ -f "$here/tools/fapack.py" ] || fail "tools/fapack.py is not here: unpack the whole download first"
python=$(command -v python3) || fail "Python 3 is needed (the package python3 of your system), and it was not found"
"$python" -I -c 'import sys; sys.exit(sys.version_info < (3, 8))' || fail "Python 3.8 or newer is needed; $python is $("$python" -V 2>&1)"
"$python" -I -c 'import argparse, hashlib, json, ssl, zipfile, zlib' 2>/dev/null ||
  fail "$python lacks a part of its standard library (ssl or zlib): install your system's whole python3 package"

todo=get
if [ "${1-}" = --check ]; then
  [ $# = 1 ] || fail "--check stands alone"
  todo=check
  shift
fi
export FAPACK_NAME=get-art.sh
exec "$python" -I "$here/tools/fapack.py" $todo --into "$here" "$@"
