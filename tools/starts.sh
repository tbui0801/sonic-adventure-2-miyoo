#!/bin/sh
# starts.sh [ROUNDS]: starts the game again and again, eight at once so that the machine is behind, and shows where one that never started stood
cd "$(dirname "$0")/.." || exit 1
docker run --rm --cpus 3 -v "$PWD:/w" -w /w sa2-miyoo-build sh -c "
ulimit -c 0
one() { SA2_PICTURES=20 SA2_DISC=disc/files SA2_PROGRAMS=build/programs SA2_SILENT=\$((\$1 % 2)) SA2_CARD=/tmp/c\$1 timeout -s ABRT -k 2 14 qemu-arm -L /usr/arm-linux-gnueabihf build/sa2 > /tmp/o\$1 2>&1
grep -a -q 'the end' /tmp/o\$1 && echo ok || { echo HUNG; grep -a -A2 -m1 CRASH /tmp/o\$1 | grep -oE '\b00[01][0-9a-f]{5}\b' | head -14 | xargs -r arm-linux-gnueabihf-addr2line -f -s -e build/sa2 | paste - - | grep -v '??'; }; }
for r in \$(seq ${1:-4}); do for i in 1 2 3 4 5 6 7 8; do one \$i > /tmp/r\$i & done; wait; cat /tmp/r?; done" > build/log/starts.txt 2>&1
sort build/log/starts.txt | uniq -c | sort -rn
