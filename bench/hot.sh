#!/bin/sh
# hot.sh PICTURES PROGRAM [ARG...]: which functions the program's instructions go to, millions a picture. Runs in qemu; ENV="A=B C=D".
# BLOCKS=FUNCTION: its blocks too.
cd "$(dirname "$0")/.." || exit 1
[ -f build/bench/qemu-plugin.h ] || curl -sSfL -o build/bench/qemu-plugin.h https://raw.githubusercontent.com/qemu/qemu/v7.2.0/include/qemu/qemu-plugin.h
n=$1; shift
caffeinate -i docker run --rm --cpus ${CPUS:-2} -v "$PWD:/w" -w /w sa2-miyoo-build sh -c "
[ build/bench/hot.so -nt bench/hot.c ] || gcc -O2 -shared -fPIC -Ibuild/bench -o build/bench/hot.so bench/hot.c || exit 1
export $ENV A=1; ulimit -c 0
qemu-arm -plugin build/bench/hot.so -L /usr/arm-linux-gnueabihf $* > build/log/hot.txt 2>&1
arm-linux-gnueabihf-nm -n --defined-only $1 | grep -i ' t ' > /tmp/names
python3 - $n << E
import bisect, collections, sys
names = [(int(l.split()[0], 16) & ~1, l.split()[2]) for l in open('/tmp/names')]
at = [a for a, _ in names]; t = collections.Counter()
for l in open('/tmp/hot'):
    a, c = l.split(); a = int(a, 16); i = bisect.bisect_right(at, a) - 1
    t[names[i][1] if i >= 0 and a < at[-1] + 65536 and a - at[i] < 200000 else 'libraries'] += int(c)
n = float(sys.argv[1]); print('total %.2f' % (sum(t.values()) / 1e6 / n))
only = '$BLOCKS'
if only:
    b = collections.Counter()
    for l in open('/tmp/hot'):
        a, c = l.split(); a = int(a, 16); i = bisect.bisect_right(at, a) - 1
        if i >= 0 and names[i][1] == only: b[a] += int(c)
    for a, c in sorted(b.items()):
        if c / 1e6 / n > .03: print('  %x %.2f' % (a, c / 1e6 / n))
for k, c in t.most_common(${TOP:-22}): print('%8.2f  %s' % (c / 1e6 / n, k))
E"
