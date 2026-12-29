"""disc_data.py PROGRAM: the addresses of the data port/disc_data.txt names for it, for the linker; used only where nothing defines them.
disc_data.py --end PROGRAM: where its room for models starts: behind the disc's copy where that is needed, else right behind its head."""
import re, sys
if sys.argv[1] == '--end':
    names = [l.split()[0] for l in open('port/disc_data.txt') if l.strip()]
    if sys.argv[2] in names: print(next(l.split()[0] for l in open('decomp/config/%s/symbols.txt' % sys.argv[2]) if l.split()[1:2] == ['stage_model_build_area']))
    else: print('0x8c500100')
    sys.exit()
want = [n for l in open('port/disc_data.txt') if l.split()[:1] == [sys.argv[1]] for n in l.split()[1:]]
for l in open('decomp/config/%s/symbols.txt' % sys.argv[1]):
    f = l.split()
    if len(f) > 1 and re.fullmatch(r'\w+', f[1]) and any(f[1] == n or n.endswith('_') and re.match(n + r'(texlist|model|object)_\d+$', f[1]) for n in want):
        print('PROVIDE(%s = %s);' % (f[1], f[0]))
