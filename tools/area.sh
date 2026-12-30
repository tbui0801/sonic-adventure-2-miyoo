#!/bin/sh
# area.sh NAME AREA CARD KEYS PICTURES: Chao World straight to an area (port/chao_panel.c: 5 the races' hall, 6 the kindergarten), with a copy of a card's folder;
# pictures on build/area-NAME.png. EACH=, SKIP=, LAST=how many pictures of the end
cd "$(dirname "$0")/.." || exit 1
mkdir -p build/old; test ! -e build/area-card-$1 || mv build/area-card-$1 build/old/area-card-$1-$(date +%s)
cp -R "$3" build/area-card-$1
RUN=area-$1 CPUS=1 LINES_SHOWN=900 sh tools/try.sh ${MOST:-55} SA2_STAGE=90 SA2_SILENT=1 SA2_SKIP=${SKIP:-10} SA2_FINE_SHOTS=1 SA2_EACH=${EACH:-6} SA2_PICTURES=$5 SA2_CARD=build/area-card-$1 SA2_CHAO_AREA=$2 "SA2_KEYS=$4" ${MORE:-SA2_X=1} ${MORE2:-SA2_Y=1} > build/log/area-$1.txt 2>&1
echo "== $1"; grep -aE 'CRASH|ended|chao world|asks|no program' build/log/area-$1.txt; grep -a -A12 "CRASH" build/log/area-$1.txt | tail -12 | cut -c1-200
python3 -I tools/sheet.py build/area-$1.png 5 $(ls build/shots-area-$1/*.ppm | tail -${LAST:-25}); sips -Z 1700 build/area-$1.png > /dev/null
