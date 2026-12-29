#!/bin/sh
# long.sh "STAGE:CHARACTER..." [SECONDS] [SEED]: random play, as fast as it goes and again after each end, three at a time; a line for each
cd "$(dirname "$0")/.." || exit 1
mkdir -p build/log/long
caffeinate -i docker run --rm --cpus 3 --shm-size 128m -v "$PWD:/w" -w /w sa2-miyoo-build sh -c '
ulimit -c 0
export SA2_DISC=disc/files SA2_PROGRAMS=build/programs SA2_SILENT=1 SA2_SKIP=300 SA2_AGAIN=1
one() { s=${1%:*}; c=${1#*:}; l=build/log/long/$s-$c.txt
keys=$(python3 -c "
import random, sys
r = random.Random(sys.argv[1]); out = [\"up:100-99999\"]; t = 150
while len(out) < 60:
    n = r.randrange(20, 160); out.append(\"%s:%d-%d%s\" % (r.choice([\"left\", \"right\", \"a\", \"a\", \"b\", \"b\", \"x\", \"down\"]), t, t + n * 3, r.choice([\"\", \"/30\", \"/12\"]))); t += n
print(\",\".join(out))" "$s$c$3")
SA2_CARD=/tmp/card$s$c SA2_STAGE=$s SA2_CHARACTER=$c SA2_KEYS=$keys timeout -k 2 $2 qemu-arm -L /usr/arm-linux-gnueabihf build/sa2 > $l 2>&1
echo "$s:$c $(grep -a -m1 -E "CRASH|stops" $l || echo fine), $(grep -a -c ^again $l) ends, $(grep -a ^step $l | tail -1 | cut -d, -f1-3)"; }
echo $1 | tr " " "\n" > /tmp/all
for k in 0 1 2; do (awk "NR%3==$k" /tmp/all | while read i; do one $i $2 $3; done) & done; wait' _ "$1" "${2:-30}" "${3:-1}"
