#!/bin/bash
# preset_parts.sh: what the preset Medium costs over Low on a small card, part by part. From the folder that holds visuals/ (V and INIT with whole paths):
#   V=<viewer> INIT="--init <your init>" bash render/tools/preset_parts.sh <out folder>      (or INIT="--fa <game folder> --data gamedata")
# 3 fixed views of SETONS_R x 13 looks at 1280x720; the first run of a look compiles its shaders, so each is run twice and
# the second counts. About 78 runs of 5-15 s. At the end a table: card ms by stage (preset_parts.txt), to send back.
V=${V:?the viewer}; O=${1:?out folder}; mkdir -p "$O"
export MOHO64_FIXES_DIR=${MOHO64_FIXES_DIR:-$(cd "$(dirname "$0")/../.." && pwd)/data/fixes}
BASE="--maps visuals/maps --map /maps/SETONS_R/SETONS_R.scmap --remasters visuals/work --shadow-size 2048 --msaa 1 --sharpen 0 --texture-detail 1 --texture-streaming 512 --size 1280x720 --time-of-day 12 --weather clear --fixed-step --novsync --frames 180 --timings --timings-from 60"
LOW="--effects-quality 0.5 --no-fx-mirror --no-shore-soak"
SOFT="--soft-shadows --contact-shadows --shadow-mask-share --ao-half"
declare -A X=(
 [low]="$LOW" [med]="$SOFT --ground-cover --battle-scars --leaf-light --deep-tracks --wildlife --plants-react --ground-parallax --remastered-tarmacs --mud-mask --mark-relief --ground-matt --plants-far --plants-round --plant-models --blasts --smoke --unit-scars --hot-metal --movement-dust --volume-explosions --exhausts --remastered-build --energy-shields --effects-quality 0.75"
 [soft]="$LOW $SOFT" [softonly]="$LOW --soft-shadows --shadow-mask-share" [contact]="$LOW --contact-shadows --ao-half" [cover]="$LOW --ground-cover" [coverfar]="$LOW --ground-cover --plants-far --plants-round --plant-models"
 [react]="$LOW --ground-cover --plants-react" [parallax]="$LOW --ground-parallax --mud-mask --mark-relief --ground-matt" [mirror]="--effects-quality 0.5 --no-shore-soak" [soak]="--effects-quality 0.5 --no-fx-mirror"
 [battle]="$LOW --blasts --smoke --unit-scars --hot-metal --movement-dust --volume-explosions --exhausts --remastered-build --energy-shields" [aniso4]="$LOW --ground-aniso 4")
for v in start:312,672,45,45,20 beach:626,254,60,40,20 battle:475,555,70,50,20; do n=${v%%:*}
 for k in low med soft softonly contact cover coverfar react parallax mirror soak battle aniso4; do for r in 1 2; do
  $V $INIT $BASE --cam ${v#*:} ${X[$k]} --screenshot "$O/${n}_$k.png" > "$O/${n}_$k.log" 2>&1 || echo "${n}_$k exit $?"
 done; echo "${n}_$k $(grep -a 'gpu: whole frame' "$O/${n}_$k.log" | tr -s ' ' | tail -1)"; done; done | tee "$O/preset_parts.txt"
for n in start beach battle; do for k in low med; do echo "== ${n}_$k"; grep -a 'gpu: ' "$O/${n}_$k.log" | tr -s ' '; done; done >> "$O/preset_parts.txt"
