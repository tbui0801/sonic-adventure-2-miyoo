#!/bin/sh
# census.sh IMAGE [CFLAGS]: compiles every C file of one of the game's programs for the Miyoo; says which fail. Runs in sa2-miyoo-build.
cd /w/decomp; image=$1; shift; out=/w/build/obj/$image; mkdir -p "$out"
CF="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm -O2 -std=gnu17 -fsigned-char -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks -fsingle-precision-constant -ffp-contract=off -w -DSHZ_TLS_MODEL=0 -DNONMATCHING -DNDEBUG -include /w/include/miyoo.h"
INC="-I/w/include -I/w/gen/$image -I/w/gen/$image/src -I/w/gen/$image/modules -I/w/gen/$image/sdk -Isdk/include -Isrc -Imodules -I. -I/w/third_party/sh4zam/include"
export CF INC out image
grep -oE '(src|modules|sdk)/[A-Za-z0-9_/.]+\.c' "config/$image/splits.txt" | sort -u | grep -E "${ONLY:-.}" | xargs -P 3 -I{} sh -c 'f={}; v=/w/gen/$image/variants/${f%.c}; case $f in src/main.c) x="-D__alignof__(x)=32";; *) x=;; esac; o=$out/$(echo {} | tr / _).o; if arm-linux-gnueabihf-gcc $CF $x -I$v $INC -c {} -o $o 2>$o.err; then rm $o.err; echo "OK {}"; else echo "FAIL {} $(grep -m1 error: $o.err)"; fi' > "/w/build/census-$image.txt"
echo "$image: $(grep -c ^OK /w/build/census-$image.txt) ok, $(grep -c ^FAIL /w/build/census-$image.txt) failed"
