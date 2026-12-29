#!/bin/sh
# where_crash.sh LOG [PROGRAM]: the addresses of a crash in a log, as lines of the source; PROGRAM is the overlay loaded (the log's last by default)
cd "$(dirname "$0")/.." || exit 1
p=${2:-$(grep -a '^program' "$1" | tail -1 | cut -d' ' -f2)}
docker run --rm -v "$PWD:/w" -w /w sa2-miyoo-build sh -c 'grep -a -A3 CRASH "$1" | grep -oE "\b[0-9a-f]{8}\b" | while read a; do case $a in 000*|001*) echo "$a $(arm-linux-gnueabihf-addr2line -f -s -e build/sa2 $a | paste - -)";; 200*) echo "$a $(arm-linux-gnueabihf-addr2line -f -s -e build/programs/$2.elf $a | paste - -)";; esac; done | grep -v "??" | head -${MOST:-24}' _ "$1" "$p"
