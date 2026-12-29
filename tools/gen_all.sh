#!/bin/sh
# gen_all.sh: the data of all the game's programs (tools/gen_image.sh), JOBS side by side; one that is done is not done again. Runs in sa2-miyoo-build.
cd "$(dirname "$0")/.." || exit 1
export PRSKIT=build/prskit-linux
mkdir -p build/log build/bin build/gen-done
[ -x $PRSKIT ] || cc -O2 -o $PRSKIT decomp/tools/prskit/*.c || exit 1
all=$(cd decomp/config && ls -d */splits.txt | sed 's#/.*##')
n=$(echo "$all" | wc -l); i=0
for image in $all; do
    i=$((i + 1))
    [ -f "build/gen-done/$image" ] && continue
    echo "$i of $n: $image"
    sh tools/gen_image.sh "$image" "${JOBS:-4}" > "build/log/gen-$image.txt" 2>&1 || { tail -3 "build/log/gen-$image.txt"; exit 1; }
    touch "build/gen-done/$image"
done
