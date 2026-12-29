#!/bin/sh
# pictures.sh: the icon and the picture for Ports, out of the game itself: its title, drawn in the emulator. Runs in sa2-miyoo-build.
cd "$(dirname "$0")/.." || exit 1
shots=build/shots-title; rm -rf $shots; mkdir -p $shots
SA2_DISC=disc/files SA2_PROGRAMS=build/programs SA2_CARD=/tmp/none SA2_SHOTS=$shots SA2_SILENT=1 SA2_SKIP=10 SA2_FINE_SHOTS=1 SA2_EACH=6 SA2_PICTURES=700 SA2_KEYS=start:60-420/60 \
    timeout 110 qemu-arm -L /usr/arm-linux-gnueabihf build/sa2 > build/log/title.txt 2>&1
python3 -I tools/pictures.py $shots build/icon.png build/ports.png
