#!/bin/sh
# pack.sh: the app's folder for the card, in build/card/App/SonicAdventure2. It holds the user's own disc files: never share it.
# Of the disc, it takes the game's whole folder but the films, which are not played (.SFD, .M1V): 1 GB.
cd "$(dirname "$0")/.." || exit 1
to=build/card/App/SonicAdventure2
rm -rf "$to"; mkdir -p "$to/disc"
mkdir -p "$to/programs"
docker run --rm -v "$PWD:/w" -w /w sa2-miyoo-build sh -c 'to=$1; cp build/sa2 $to/sa2; cp build/programs/*.elf $to/programs/; arm-linux-gnueabihf-strip $to/sa2 $to/programs/*.elf' _ "$to" || exit 1
cat > "$to/config.json" <<'E'
{ "label": "Sonic Adventure 2", "icon": "icon.png", "launch": "launch.sh", "description": "Story, stages and Chao World. MENU keeps your place" }
E
cat > "$to/launch.sh" <<'E'
#!/bin/sh
# With a file named demo next to this, the game plays its own recorded ride, the same every time, to compare speeds.
cd "$(dirname "$0")" || exit 1
# Sound goes through the system's audio server where one runs, by way of its libpadsp.so.
unset LD_PRELOAD
if pgrep audioserver > /dev/null 2>&1; then
    for p in /mnt/SDCARD/miyoo/lib/libpadsp.so /customer/lib/libpadsp.so; do [ -f "$p" ] && { export LD_PRELOAD="$p"; break; }; done
fi
export SDL_AUDIODRIVER=dsp
export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:/mnt/SDCARD/miyoo/lib:/customer/lib"
{ echo performance > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor; } 2>/dev/null
CPU1=/sys/devices/system/cpu/cpu1/online
[ -f "$CPU1" ] && [ "$(cat "$CPU1" 2>/dev/null)" = 0 ] && { echo 1 > "$CPU1"; } 2>/dev/null
export SA2_DISC=disc SA2_PROGRAMS=programs SA2_CARD=saves SA2_STATE=state
mkdir -p saves
[ -f demo ] && export SA2_DEMO=1
[ -f log.txt ] && mv log.txt log-before.txt
{ uname -a; cat /sys/devices/system/cpu/online /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq; grep -E 'MemTotal|MemAvail|SwapTotal' /proc/meminfo; grep stack /proc/self/maps; } > log.txt 2>&1
chmod +x ./sa2 2>/dev/null
exec ./sa2 >> log.txt 2>&1
E
cp build/icon.png "$to/icon.png" 2>/dev/null
chmod +x "$to/launch.sh" "$to/sa2"
mkdir -p "$to/disc/SONIC2"
# on a Mac clones, which take no room of their own
clone=; cp -c Makefile build/clone-test 2>/dev/null && clone=-c; rm -f build/clone-test
(cd disc/files/SONIC2 && find . -type d) | while read -r d; do mkdir -p "$to/disc/SONIC2/$d"; done
(cd disc/files/SONIC2 && find . -type f ! -iname '*.sfd' ! -iname '*.m1v' ! -name .checked) | while read -r f; do cp $clone "disc/files/SONIC2/$f" "$to/disc/SONIC2/$f" || exit 1; done
du -sh "$to"
# the game in Ports too: Onion's Game Switcher takes only games started from there
ports=build/card/Roms/PORTS
rm -rf "$ports"; mkdir -p "$ports/Shortcuts" "$ports/Imgs"
cat > "$ports/Shortcuts/Sonic Adventure 2.port" <<'E'
#!/bin/sh
# Hands over to App/SonicAdventure2/launch.sh. Started this way, MENU opens the Game Switcher.
APP=/mnt/SDCARD/App/SonicAdventure2
GameName="Sonic Adventure 2"
GameDir="../../../App/SonicAdventure2"
GameDataFile="launch.sh"
export WRAPPER_SWITCHER=/mnt/SDCARD/.tmp_update/.runGameSwitcher
cd "$APP" || exit 1
exec sh "$APP/launch.sh"
E
cp build/ports.png "$ports/Imgs/Sonic Adventure 2.png" 2>/dev/null || echo "no picture for Ports"
