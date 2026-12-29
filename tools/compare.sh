#!/bin/sh
# compare.sh [NAME...]: tools/compare.py: this build's functions run in the build container, the disc's in tools/sh4.py
cd "$(dirname "$0")/.." || exit 1
python3 tools/compare.py --inputs "$@" &&
caffeinate -i docker run --rm --cpus 2 -v "$PWD:/w" -w /w -e SA2_COMPARE=build/compare.in -e SA2_DISC=disc/files sa2-miyoo-build sh -c 'ulimit -c 0; timeout 60 qemu-arm -L /usr/arm-linux-gnueabihf build/sa2 > build/log/compare.txt 2>&1'
python3 tools/compare.py "$@"
