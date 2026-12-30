#!/bin/sh
# bench.sh [FRAME...]: old and new renderer on the kept frames: difference, and millions of instructions a picture.
cd "$(dirname "$0")/.." || exit 1
[ -f build/bench/count.so ] || { c=$(docker create miyoo-lab); docker cp -q "$c:/opt/lab/count.so" build/bench/count.so; docker rm "$c" > /dev/null; }
caffeinate -i docker run --rm --cpus ${CPUS:-2} -v "$PWD:/w" -w /w -e SHOTS=build/bench -e TIMES -e NEW_ONLY -e COARSE -e PANELS -e SA2_SMOOTH -e PVR sa2-miyoo-build sh -c '
F="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm -O2 -g1 -fno-pie -std=gnu17 -fno-strict-aliasing -fwrapv -ffp-contract=off -Wall -Wextra '"$DEFINES"'"
C=arm-linux-gnueabihf-gcc; B=build/bench
[ $B/ref.o -nt bench/pvr_ref.c ] || $C $F -w -Dpvr_draw=ref_draw -Dpvr_texture_written=ref_written -Dpvr_count=ref_count -Iport/os -c bench/pvr_ref.c -o $B/ref.o
$C $F -Iport/os -c ${PVR:-port/os/pvr.c} -o $B/new.o && $C $F -c bench/bench.c -o $B/bench.o && $C $B/bench.o $B/ref.o $B/new.o -no-pie -o $B/bench -lm -lpthread || exit 1
mkdir -p /lab
qemu-arm -plugin $B/count.so -L /usr/arm-linux-gnueabihf $B/bench '"${*:-build/frames/*.bin}"'
python3 - << E
import collections, os
t = collections.defaultdict(list)
for l in open("/lab/counts"):
    w = l.split(); t[int(w[0])].append([int(x.split(":")[1]) / 1e6 for x in w[1:]])
times = int(os.environ.get("TIMES") or 1)
for kind in (0, 1):
    r = [(sum(v[0]) / (times if kind else 1), max(v[0]) / (times if kind else 1)) for k, v in sorted(t.items()) if k > 1 and k % 2 == kind]
    if r: print(["ref", "new"][kind], "million instructions:", " ".join("%.1f" % a for a, _ in r), "| average %.1f, busiest thread %.1f" % (sum(a for a, _ in r) / len(r), sum(b for _, b in r) / len(r)))
E' || exit 1
python3 -I tools/png.py build/bench > /dev/null
