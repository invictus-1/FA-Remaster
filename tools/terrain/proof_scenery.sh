#!/bin/sh
# proof_scenery.sh [terrain.exe]: every planted fault of the scenery must stop the tool (exit 1, no scenery file) and be found by the check it is made for; an unknown word must be named; without a fault all is well.
cd "$(dirname "$0")" || exit 1; X=${1:-./build/terrain.exe}; bad=0
for f in "" "air:in the air" "held:on held ground" "near:too near" "water:in water"; do
  k=${f%%:*}; says=${f#*:}; O=out/proof_${k:-none}_$$; $X run settings/corner.json --cpu --out $O --threads 2 --set 'pictures={}' --set "scenery={\"planted_fault\":\"$k\"}" > $O.log 2>&1; e=$?
  n=$(ls $O/maps/TX_CORNER 2>/dev/null | grep -c "decor.bin"); if [ -z "$k" ]; then [ $e = 0 ] && [ "$n" -ge 1 ]; else [ $e = 1 ] && [ "$n" = 0 ] && grep -A5 "scenery check" $O.log | grep -q "$says"; fi && s=ok || { s=FAIL; bad=1; }
  echo "$s    scenery, planted fault '${k:-none}': exit $e, $n files, $(grep -A1 'scenery check' $O.log | tr '\n' ' ')"
done
O=out/proof_word_$$; $X run settings/corner.json --cpu --out $O --threads 2 --set 'pictures={}' --set 'scenery={"woods":{"spacingg":1}}' > $O.log 2>&1
grep -q spacingg $O.log && echo "ok    an unknown word is named" || { echo "FAIL  an unknown word is not named"; bad=1; }
exit $bad
