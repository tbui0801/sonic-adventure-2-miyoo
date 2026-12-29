#!/bin/sh
# translate.sh: every source with Dreamcast assembly in it, as C, into build/trans/
cd "$(dirname "$0")/../decomp"; ok=0; bad=0; rm -rf ../build/trans; mkdir -p ../build/trans
for f in $(grep -rl "pragma inline_asm" sdk/ninja/*.c src modules | grep '\.c$') sdk/ninja/njDirectDraw.src sdk/ninja/njDirectDrawClip.src sdk/ninja/njMem.src sdk/ninja/njSprite.src src/collision/mesh.src src/system/prs.src modules/chao/pose_matrix.src; do
  if python3 -I ../tools/sh2c.py $f ../build/trans/${f%.c}.c 2>../build/err; then ok=$((ok+1)); else bad=$((bad+1)); echo "$f: $(tail -1 ../build/err)"; fi; done
python3 ../tools/mesh_fix.py ../build/trans/src/collision/mesh.src.c || exit 1
echo "$ok translated, $bad not"
