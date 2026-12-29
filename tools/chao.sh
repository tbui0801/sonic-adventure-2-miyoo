#!/bin/sh
# chao.sh KINDS...: a Chao is made in the garden and given each thing of KINDS (see test() in port/chao_panel.c), one run for each word, side by side;
# what the panel noted goes to build/log/chao-KINDS.txt, pictures to build/shots-chao-KINDS. EACH=, PICTURES= as SA2_EACH, SA2_PICTURES
cd "$(dirname "$0")/.." || exit 1
for k in "$@"; do RUN=chao-$k CPUS=1 LINES_SHOWN=900 sh tools/try.sh ${SECONDS_MOST:-55} SA2_STAGE=90 SA2_SILENT=1 SA2_SKIP=${SKIP:-15} SA2_FINE_SHOTS=1 SA2_EACH=${EACH:-12} SA2_PICTURES=${PICTURES:-2700} SA2_CARD=/tmp/c SA2_CHAO_TEST=$k $MORE > build/log/chao-$k.txt 2>&1 & done; wait
for k in "$@"; do echo "== $k"; grep -aE '^chao |CRASH|stops|panel|ended|pictures;' build/log/chao-$k.txt; sips -Z 1600 build/shots-chao-$k/sheet.png --out build/chao-$k.png > /dev/null; done
