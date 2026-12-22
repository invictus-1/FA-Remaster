#!/bin/sh
# proof_scenery.sh [terrain.exe]: every planted fault of the scenery must stop the tool (exit 1, no scenery file); an unknown word must be named; without a fault all is well.
cd "$(dirname "$0")" || exit 1; X=${1:-./build/terrain.exe}; bad=0
for f in "" air held near water; do
  O=out/proof_${f:-none}_$$; $X run settings/corner.json --cpu --out $O --threads 2 --set 'pictures={}' --set "scenery={\"planted_fault\":\"$f\"}" > $O.log 2>&1; e=$?
  n=$(ls $O/maps/TX_CORNER 2>/dev/null | grep -c "decor.bin"); if [ -z "$f" ]; then [ $e = 0 ] && [ "$n" -ge 1 ]; else [ $e = 1 ] && [ "$n" = 0 ]; fi && s=ok || { s=FAIL; bad=1; }
  echo "$s    scenery, planted fault '${f:-none}': exit $e, $n files, $(grep -m1 'scenery check' $O.log)"
done
O=out/proof_word_$$; $X run settings/corner.json --cpu --out $O --threads 2 --set 'pictures={}' --set 'scenery={"woods":{"spacingg":1}}' > $O.log 2>&1
grep -q spacingg $O.log && echo "ok    an unknown word is named" || { echo "FAIL  an unknown word is not named"; bad=1; }
exit $bad
