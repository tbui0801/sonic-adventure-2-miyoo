#!/bin/sh
# probe.sh FILE [NAME=VALUE...]: FILE (a changed copy of decomp/FILE, at build/probe/$(basename FILE)) takes the place of
# the real one in a throwaway build/probe/sa2, which then runs; what it says goes to build/log/probe.txt.
cd "$(dirname "$0")/.." || exit 1
f=$1; shift; o=build/arm/main/${f%.c}.o; b=$(basename "$f" .c)
caffeinate -i docker run --rm --cpus 2 -v "$PWD:/w" -w /w sa2-miyoo-build sh -c "
make -n -W decomp/$f $o | sed 's/^mkdir[^;]*; //; s#-c decomp/$f .*#-Idecomp/$(dirname "$f") -c build/probe/$b.c -o build/probe/$b.o -MF /dev/null#' | sh || exit 1
make -n -W $o build/sa2 | grep -- '-o build/sa2' | sed 's#-o build/sa2 #-o build/probe/sa2 #; s#$o#build/probe/$b.o#' | sh || exit 1
export SA2_DISC=disc/files $*; ulimit -c 0; timeout ${SECONDS_MOST:-50} qemu-arm -L /usr/arm-linux-gnueabihf build/probe/sa2 > build/log/probe.txt 2>&1"
