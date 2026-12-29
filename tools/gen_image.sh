#!/bin/sh
# gen_image.sh IMAGE JOBS: the C data one of the game's programs takes from the disc, into gen/, by the decompilation's generator.
set -eu
cd "$(dirname "$0")/.."; root=$PWD; image=$1; jobs=${2:-2}
if [ "$image" = 1st_read ]; then from=$root/disc/files/1ST_READ.BIN
else
    from=$root/build/bin/$image.bin
    [ -f "$from" ] || ${PRSKIT:-./build/prskit} decompress "disc/files/SONIC2/$(echo "$image" | tr a-z A-Z).PRS" "$from"
fi
cd decomp; mkdir -p "$root/gen/$image"
grep -oE '(src|modules|sdk)/[A-Za-z0-9_/.]+\.c' "config/$image/splits.txt" | sort -u | while read -r f; do
    if [ -d "offsets/${f%.c}" ] || ls offsets/"${f%.c}"* >/dev/null 2>&1; then echo "$f"; fi; done > "$root/build/$image.bodies"
wc -l < "$root/build/$image.bodies"
xargs -P "$jobs" -I{} sh -c 'python3 -B tools/body_data.py "$1" "$2" "$3" --original "$4" >/dev/null 2>"$5/$(echo $2 | tr / _).log" && rm -f "$5/$(echo $2 | tr / _).log" || echo "FAIL $2"' _ "$image" {} "$root/gen/$image" "$from" "$root/build/log" < "$root/build/$image.bodies"
