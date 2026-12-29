#!/bin/sh
# story.sh [STORY or STORY:STEP...]: every cutscene of the stories (1 hero, 2 dark, 3 last), as fast as it goes, until the stage after it starts; a line for each
cd "$(dirname "$0")/.." || exit 1
steps=$(python3 - ${*:-1 2 3} <<'P'
import re, sys
s = open('decomp/src/system/sequence.c').read()
for n in sys.argv[1:]:
    if ':' in n: print(n, end=' '); continue
    t = re.search(r'static struct sequence_step %s_steps\[\] = \{(.*?)\n\};' % {'1': 'hero', '2': 'dark', '3': 'last'}[n], s, re.S).group(1)
    kinds = re.findall(r'\{(STEP_\w+)', t)
    print(' '.join('%s:%d' % (n, i) for i, k in enumerate(kinds) if k in ('STEP_EVENTS', 'STEP_ENDING') and (i == 0 or kinds[i - 1] == 'STEP_STAGE')), end=' ')
P
)
mkdir -p build/log/story
caffeinate -i docker run --rm --cpus ${CPUS:-3} --shm-size 128m -v "$PWD:/w" -w /w sa2-miyoo-build sh -c "
ulimit -c 0; export SA2_DISC=disc/files SA2_PROGRAMS=build/programs SA2_SILENT=1 SA2_SKIP=30
one() { n=\$(echo \$1 | tr : -); l=build/log/story/\$n.txt; SA2_CARD=/tmp/c\$n SA2_STORY=\$1 timeout -k 2 ${MOST:-75} qemu-arm -L /usr/arm-linux-gnueabihf build/sa2 > \$l 2>&1 & p=\$!
while kill -0 \$p 2>/dev/null && ! grep -a -q -E 'program (stg|boss|cart|advert)|CRASH' \$l; do sleep .5; done; kill \$p 2>/dev/null; wait \$p 2>/dev/null
echo \"\$1 \$(grep -a -m1 -E 'CRASH|stops' \$l) -> \$(grep -a -E '^program' \$l | tail -1), \$(grep -a -c '^film' \$l) films, \$(grep -a '^step' \$l | tail -1 | cut -d, -f1)\"; }
echo $steps | tr ' ' '\n' | grep . > /tmp/all
for k in 0 1 2; do (awk \"NR%3==\$k\" /tmp/all | while read s; do one \$s; done) & done; wait"
