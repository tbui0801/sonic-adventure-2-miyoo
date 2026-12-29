#!/bin/sh
# missing.sh: what the main program and City Escape together still call that nothing defines. Runs in sa2-miyoo-build.
cd /w/build/obj
NM=arm-linux-gnueabihf-nm
find 1st_read stg13 -name '*.o' | while read -r o; do $NM "$o" | sed "s#^#$(basename "$o" .c.o) #"; done > ../nm.txt
awk '$(NF-1) ~ /^[TDBRVWC]$/ {print $NF}' ../nm.txt | sort -u > ../defined.txt
# only what the game's own code reaches: start at src/ and modules/, follow calls into the SDK
python3 - <<'PY'
import collections
defs, und = {}, collections.defaultdict(set)
for l in open('/w/build/nm.txt'):
    w = l.split()
    f, t, n = w[0], w[-2], w[-1]
    if t in 'TDBRVWC': defs.setdefault(n, f)
    elif t == 'U': und[f].add(n)
skip = ('sdk_access', 'sdk_modem', 'sdk_network', 'sdk_nexgen')
todo = [f for f in und if f.startswith(('src_', 'modules_'))]; seen = set(todo); miss = collections.defaultdict(set)
while todo:
    f = todo.pop()
    for n in und[f]:
        g = defs.get(n)
        if g is None: miss[n].add(f)
        elif g not in seen and not g.startswith(skip): seen.add(g); todo.append(g)
libc = set('memcpy memset memmove memcmp strcpy strlen sinf cosf sqrtf'.split())
miss = {n: v for n, v in miss.items() if n not in libc and not n.startswith('__aeabi')}
empty = 0
print('files reached:', len(seen), ' missing:', len(miss))
g = collections.Counter('SDK '+min(v).split('_')[1] if min(v).startswith('sdk') else 'game' for v in miss.values()); print(dict(g))
direct = {n for n, v in miss.items() if any(not f.startswith('sdk_') for f in v)}
print('called directly by the game:', len(direct)); print(' '.join(sorted(direct)))
print('--- only by the SDK:'); print(' '.join(sorted(set(miss) - direct)))
PY
