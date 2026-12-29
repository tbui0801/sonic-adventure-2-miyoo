#!/bin/sh
# sweep.sh "STAGE:CHARACTER..." [SECONDS]: each stage on its own for a while, three at a time; a line for each, pictures in build/shots-sweep/STAGE
cd "$(dirname "$0")/.." || exit 1
mkdir -p build/log/sweep build/shots-sweep
caffeinate -i docker run --rm --cpus 3 --shm-size 128m -v "$PWD:/w" -w /w sa2-miyoo-build sh -c "
ulimit -c 0
one() { s=\${1%:*}; c=\${1#*:}; mkdir -p /tmp/p\$s build/shots-sweep/\$s; l=build/log/sweep/\$s.txt
SA2_FINE_SHOTS=1 SA2_DISC=disc/files SA2_PROGRAMS=build/programs SA2_SILENT=1 SA2_CARD=/tmp/card\$s SA2_STAGE=\$s SA2_CHARACTER=\$c SA2_SHOTS=/tmp/p\$s SA2_EACH=${EACH:-60} SA2_KEYS=$KEYS timeout -k 2 ${2:-18} qemu-arm -L /usr/arm-linux-gnueabihf build/sa2 > \$l 2>&1; echo ended \$? >> \$l
python3 -I tools/png.py /tmp/p\$s > /dev/null; cp /tmp/p\$s/sheet.png build/shots-sweep/\$s/ 2>/dev/null
echo \"\$s \$(grep -a -m1 -E 'CRASH|stops' \$l || echo fine) \$(tail -1 \$l) \$(grep -a ^step \$l | tail -1 | cut -c1-60)\"; }
n=0; for i in $1; do one \$i & n=\$((n+1)); [ \$((n % 3)) = 0 ] && wait; done; wait"
