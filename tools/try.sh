#!/bin/sh
# try.sh SECONDS [NAME=VALUE...]: run the program without a screen in the build container; pictures go to build/shots
# and what it said to $log. A crash's addresses are turned into source lines.
cd "$(dirname "$0")/.." || exit 1
seconds=$1; shift
shots=build/shots${RUN:+-$RUN}; log=build/log/run${RUN:+-$RUN}.txt     # RUN=NAME keeps two runs apart
mkdir -p build/old build/log; test ! -e $shots || mv $shots build/old/$(basename $shots)-$(date +%s)   # the last ones are kept, aside
mkdir -p $shots
env=
for e in "$@"; do env="$env -e $e"; done
caffeinate -i docker run --rm --cpus ${CPUS:-2} --shm-size 64m -v "$PWD:/w" -w /w -e SA2_DISC=disc/files -e SA2_PROGRAMS=build/programs -e SA2_SHOTS=$shots $env sa2-miyoo-build sh -c "
ulimit -c 0
timeout -k 2 $seconds qemu-arm -L /usr/arm-linux-gnueabihf build/sa2 > $log 2>&1; echo ended \$? >> $log
grep -a -A3 CRASH $log | grep -oE '\b0[01][0-9a-f]{6}\b' | head -26 | xargs -r arm-linux-gnueabihf-addr2line -f -s -i -e build/sa2 | paste - - >> $log"
tail -${LINES_SHOWN:-45} $log
python3 -I tools/png.py $shots
