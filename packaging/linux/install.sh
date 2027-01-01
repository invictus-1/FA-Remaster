#!/bin/sh
# FA Remastered for Linux: puts the game into your applications menu, or takes it out again. It copies nothing: the game
# stays in this folder. No password, no download; nothing of the game's or of FAF's files is changed.
#
#   ./install.sh                  the menu entry (and says what this PC may lack)
#   ./install.sh --without-faf    play from the plain game's files; --with-faf: from FAF's
#   ./install.sh --game <folder>  where Forged Alliance is, when it is not found by itself (the folder with gamedata)
#   ./install.sh --faf <folder>   where FAF is, when it is not in ~/.faforever
#   ./install.sh --check          only look, change nothing
#   ./install.sh --remove         takes the menu entry out; delete this folder afterwards and the game is gone
set -eu

here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
program=$here/fa-remastered
settings=$here/install.cfg
choices=$here/choices.cfg  # (the same lines, not in the download: a new version unpacked over this folder brings its own install.cfg)
menu=${XDG_DATA_HOME:-$HOME/.local/share}
entry=$menu/applications/fa-remastered.desktop
icon=$menu/icons/hicolor/256x256/apps/fa-remastered.png

say() { printf '%s\n' "$*"; }
fail() { printf 'install.sh: %s\n' "$*" >&2; exit 1; }

files='' game='' faf='' todo=install
while [ $# -gt 0 ]; do
  case $1 in
    --with-faf) files=faf ;;
    --without-faf) files=plain ;;
    --game | --faf)
      [ $# -ge 2 ] || fail "$1 wants a folder"
      folder=$(CDPATH='' cd -- "$2" 2>/dev/null && pwd -P) || fail "$2 is no folder"
      if [ "$1" = --game ]; then game=$folder; else faf=$folder; fi
      shift ;;
    --check) todo=check ;;
    --remove) todo=remove ;;
    -h | --help) sed -n '2,11s/^# \{0,1\}//p' "$0"; exit 0 ;;
    *) fail "unknown: $1 (./install.sh --help)" ;;
  esac
  shift
done
[ "$(id -u)" != 0 ] || fail "run it as yourself, without sudo: the menu entry is yours alone"
[ -f "$program" ] || fail "the program is not beside this script: unpack the whole download first"
# (a line break or another control character in a path cannot stand in the files written below)
for path in "$here" "$game" "$faf"; do
  case $path in *[[:cntrl:]]*) fail "a folder's name holds a control character: $path" ;; esac
done

# (GNOME's menu refuses an entry whose program lies in a folder with a % in its name, however it is written)
case $todo$here in install*%*) fail "the folder's name holds a %, which the applications menu cannot start: rename it, then run this again" ;; esac

if [ "$todo" = remove ]; then
  for f in "$entry" "$icon"; do if [ -f "$f" ]; then rm -f -- "$f"; say "removed $f"; fi; done
  command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$menu/applications" 2>/dev/null || :
  say "The menu entry is gone. Your settings, replays and saved games were left where they are; delete this folder to remove the game itself."
  exit 0
fi

# ---- what this PC has ----
lacks=0
lack() { lacks=$((lacks + 1)); say "  MISSING: $*"; }
say "Checking this PC:"
[ "$(uname -m)" = x86_64 ] || lack "a 64-bit Intel or AMD processor (this one is $(uname -m))"
if [ -r /proc/cpuinfo ]; then grep -qw sse4_2 /proc/cpuinfo && grep -qw popcnt /proc/cpuinfo || lack "a processor with SSE4.2 (2009 or newer)"; fi
for f in fa-remastered libSDL3.so.0 libdxcompiler.so; do
  [ -f "$here/$f" ] || { lack "$f (unpack the download again)"; continue; }
  needs=$(LC_ALL=C ldd "$here/$f" 2>&1) || :
  old=$(printf '%s\n' "$needs" | sed -n 's/.*version .\(GLIBC_[0-9.]*\|GLIBCXX_[0-9.]*\). not found.*/\1/p' | sort -u | tr '\n' ' ')
  [ -z "$old" ] || lack "a newer system: $f needs $old(Ubuntu 24.04, Fedora 39, Debian 13 or newer have it)"
  none=$(printf '%s\n' "$needs" | sed -n 's/^[[:space:]]*\([^ ]*\) => not found.*/\1/p' | sort -u | tr '\n' ' ')
  [ -z "$none" ] || lack "for $f: $none"
done
vulkan=0
for d in /usr/lib/x86_64-linux-gnu /usr/lib64 /usr/lib /lib64 /run/current-system/sw/lib; do [ -e "$d/libvulkan.so.1" ] && vulkan=1; done
[ $vulkan = 1 ] || lack "Vulkan (Ubuntu, Debian: the package libvulkan1; Fedora: vulkan-loader; Arch: vulkan-icd-loader), and your card's driver"
[ $lacks != 0 ] || say "  all there"

# ---- remastered maps and units of a newer version beside this program (moved into an older one's folder) ----
# (manifest.json says which program this is, packs/<name>.json which one a pack needs, each on a line of its own; no such line: 0.
# Only what stands before the list of files is read: a file's entry never counts)
number() { sed -n -e '/^[[:space:]]*"files"[[:space:]]*:/q' -e "s/^[[:space:]]*\"$1\"[[:space:]]*:[[:space:]]*\([0-9]\{1,9\}\)[[:space:]]*,\{0,1\}[[:space:]]*\$/\1/p" "$2" 2>/dev/null | head -n 1; }
have=$(number program "$here/manifest.json") newer=''
for f in "$here"/packs/*.json; do
  [ -f "$f" ] || continue
  needs=$(number needs_program "$f")
  [ "${needs:-0}" -le "${have:-0}" ] || { f=${f##*/}; newer="$newer ${f%.json}"; }
done
if [ -n "$newer" ]; then
  say "These remastered maps or units need a newer FA Remastered than the one in this folder:$newer"
  say "Get the newest version: unpack it into a folder of its own, take the maps and units along (README.txt, \"A new version\")"
  say "and run its install.sh. Or stay with this version and take the maps and units made for it: ./get-art.sh --from <the address of"
  say "the packs.json published with this version>"
  fail "stopped here: the applications menu and your files were left as they were"
fi
[ "$todo" != check ] || exit $((lacks > 0))

# ---- the choice of files (install.cfg; what is not asked now stays as it was) ----
# (what was chosen before: in this folder, or in the folder the menu entry names, when the new version was unpacked elsewhere)
old=$here
if [ ! -f "$choices" ] && ! grep -q '^[[:space:]]*[a-z]' "$settings" 2>/dev/null && [ -f "$entry" ]; then
  old=$(sed -n 's/^Path=//p' "$entry" | sed 's/\\\\/\\/g')
fi
was() { cat -- "$old/choices.cfg" "$old/install.cfg" 2>/dev/null | sed -n "s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*//p" | tail -n 1; }
if [ -n "$files$game$faf$(was files)$(was game)$(was faf)" ] || [ ! -f "$settings" ]; then
  [ -n "$files" ] || files=$(was files)
  [ -n "$game" ] || game=$(was game)
  [ -n "$faf" ] || faf=$(was faf)
  {
    say "# FA Remastered: which game files are played (./install.sh writes this file; it can be edited by hand)."
    say "#   files = faf | plain   with FAF, or the plain game without it; no line: with FAF where it is there"
    say "#   game  = <folder>      Forged Alliance's folder, when it is not found by itself"
    say "#   faf   = <folder>      FAF's folder, when it is not ~/.faforever"
    [ -z "$files" ] || say "files = $files"
    [ -z "$game" ] || say "game = $game"
    [ -z "$faf" ] || say "faf = $faf"
  } > "$settings.new"
  cp -f -- "$settings.new" "$choices"
  mv -f -- "$settings.new" "$settings"
fi

# ---- the game: the program itself looks for it, as at every start (no window; its settings are not touched) ----
if [ $lacks = 0 ]; then
  look=$(mktemp -d)
  said=$(env -u DISPLAY -u WAYLAND_DISPLAY MOHO64UI_NO_BOX=1 timeout 60 "$program" --frames 1 --prefs "$look/Game.prefs" --log "$look/log" 2>&1 >/dev/null) || :
  found=$(sed -n 's/^info: moho64ui: without FAF: the game is in \(.*\) ([^()]*).*$/\1 (played without FAF)/p; s/^info: moho64ui: the game is in \(.*\) ([^()]*).*$/\1 (played with FAF)/p' "$look/log" 2>/dev/null | head -n 1)
  if [ -n "$found" ]; then say "The game: $found"; else
    say "The game was not found yet (it is looked for again at every start). The program says:"
    { sed -n 's/^error: moho64ui: an installed copy cannot start: //p' "$look/log" 2>/dev/null; say "$said"; } | sed '/^$/d; s/^/  /' | head -n 8
  fi
  rm -rf -- "$look"
fi

# ---- the menu entry ----
# (Exec's rules: the path in quotes, with \ " ` $ behind a backslash, written once more for the file itself, and % doubled)
quoted=$(printf '%s' "$program" | sed -e 's/[\\"`$]/\\&/g' -e 's/\\/\\\\/g' -e 's/%/%%/g')
folder=$(printf '%s' "$here" | sed 's/\\/\\\\/g')
mkdir -p -- "$(dirname -- "$entry")" "$(dirname -- "$icon")"
cp -f -- "$here/fa-remastered.png" "$icon"
cat > "$entry.new" <<END
[Desktop Entry]
Type=Application
Name=FA Remastered
Comment=Supreme Commander: Forged Alliance on a new engine
Exec="$quoted"
Path=$folder
Icon=fa-remastered
Terminal=false
Categories=Game;StrategyGame;
StartupWMClass=fa-remastered
END
mv -f -- "$entry.new" "$entry"
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$menu/applications" 2>/dev/null || :
[ -d "$here/packs" ] || say "Our remastered maps and units are a download of their own: ./get-art.sh --help"
say "FA Remastered is in your applications menu now. It runs from $here: move that folder, and run this script again."
[ $lacks = 0 ] || say "Something is missing (above): the game will not start before it is there."
