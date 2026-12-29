"""strips.py [LOG]: sum up the display list that SA2_STRIPS=N wrote: a line for each header, with its vertices, and how many lie nowhere sensible."""
import collections, sys
listing = None; cur = None; found = collections.OrderedDict()
for l in open(sys.argv[1] if len(sys.argv) > 1 else 'build/log/run.txt'):
    if l.startswith('LIST'): listing = l.split()[1].strip(','); print(l.strip()); cur = None
    elif l.startswith('H '): cur = (listing,) + tuple(l.split()[1:5]); found.setdefault(cur, [0, 0, []])
    elif l.startswith('  ') and cur:
        p = l.split()
        try: x, y, z = map(float, p[1:4])
        except ValueError: continue
        h = found[cur]; h[0] += 1; h[1] += not (-3000 < x < 4000 and -3000 < y < 4000 and 0 < z < 10)
        if len(h[2]) < 3: h[2].append(l.strip())
for k, h in found.items(): print(*k, '|', h[0], 'vertices', h[1], 'bad |', ' / '.join(h[2][:2]))
