#!/bin/sh
# proof_other_map.sh [terrain.exe]: a map somebody else made, under the name asked for, must stay byte for byte, scenery and all, and the run must end with 1 and say so.
cd "$(dirname "$0")" || exit 1; X=${1:-./build/terrain.exe}; O=out/proof_other; D=$O/maps/TX_OTHER; mkdir -p $D/env/props
for f in TX_OTHER_scenario.lua TX_OTHER_decor.bin TX_OTHER_decor.txt TX_OTHER_surround.json TX_OTHER_surround_masks.png env/props/river_1_lod0.scm; do echo "somebody's $f" > $D/$f; done
was=$(cd $D && find . -type f -exec md5sum {} + | sort -k2); $X run settings/corner.json --cpu --threads 6 --out $O --set game.name='"TX_OTHER"' --set 'pictures={}' --set moving_water.steps=40 --set 'rivers.steps=[40,14,7,4]' > $O/log.txt 2>&1; e=$?
now=$(cd $D && find . -type f -exec md5sum {} + | sort -k2)
[ $e = 1 ] && [ "$was" = "$now" ] && grep -q "another map has this name" $O/log.txt && { echo "ok    another's map is left as it was (exit 1)"; exit 0; }; echo "FAIL  exit $e"; tail -2 $O/log.txt; exit 1
