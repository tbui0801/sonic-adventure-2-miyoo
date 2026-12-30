"""profile.py LOG BUILD_FOLDER [PROGRAM]: the functions a run with SA2_PROFILE=1 spent its time in, by core. PROGRAM: the stage's, as stg13.
Runs in the build container (needs arm-linux-gnueabihf-nm)."""
import bisect, collections, re, subprocess, sys
log = open(sys.argv[1], errors='replace').read()
got = [int(x, 16) for l in re.findall(r'^PC (.*)$', log, re.M) for x in l.split()]
maps = [(int(a, 16), int(b, 16), p.split('/')[-1]) for a, b, p in re.findall(r'^MAP (\w+)-(\w+) .* (/\S+)$', log, re.M)]
names = []
for f in [sys.argv[2] + '/sa2'] + ['%s/programs/%s.elf' % (sys.argv[2], p) for p in sys.argv[3:]]:
    for l in subprocess.run(['arm-linux-gnueabihf-nm', '-n', '--defined-only', f], capture_output=True, text=True).stdout.splitlines():
        a, k, n = l.split()[:3]
        if k in 'tT' and n[0] != '$': names.append((int(a, 16) & ~1, n))
names = sorted(set(names)); at = [a for a, _ in names]
def of(pc):
    for a, b, p in maps:
        if a <= pc < b and '.so' in p: return '[' + p + ']'
    i = bisect.bisect_right(at, pc) - 1
    return names[i][1] if i >= 0 and pc - at[i] < 200000 else '[elsewhere]'
for core in (0, 1):
    c = collections.Counter(of(x >> 1) for x in got if x & 1 == core); n = sum(c.values()) or 1
    print('core %d, %d samples' % (core, n))
    for k, v in c.most_common(28): print('  %5.1f%%  %s' % (100 * v / n, k))
