"""protos.py: every function of the game and the SDK that takes and returns only numbers, points, angles and matrices,
with where the disc's own copy lies, into build/protos.txt: NAME ADDRESS RETURN ARGS. compare.py runs both copies."""
import glob, re, sys
where = {}
for l in open('decomp/config/1st_read/symbols.txt'):
    p = l.split()
    if len(p) >= 2 and p[0].startswith('0x'): where[p[1]] = int(p[0], 16)
kinds = {'Float': 'f', 'float': 'f', 'f32': 'f', 'Angle': 'a', 'Sint32': 'i', 'Uint32': 'i', 'int': 'i', 'Int': 'i', 'Bool': 'i', 'Sint16': 'h', 'Uint16': 'H', 'void': '-',
         'NJS_VECTOR*': 'v', 'NJS_POINT3*': 'v', 'NJS_MATRIX*': 'm', 'struct angles*': 'g', 'Angle3*': 'g', 'Float*': 'v', 'Angle*': 'p', 'struct task_work*': 't', 'NJS_PLANE*': 'v', 'NJS_LINE*': 'v', 'NJS_SPHERE*': 'v', 'NJS_POINT2*': 'v'}
found = {}
for f in glob.glob('decomp/src/**/*.c', recursive=True) + glob.glob('decomp/sdk/ninja/*.c') + glob.glob('decomp/src/**/*.h', recursive=True) + glob.glob('decomp/sdk/include/*.h') + ['port/math.c']:
    t = re.sub(r'/\*.*?\*/', ' ', open(f, errors='replace').read(), flags=re.S)
    for m in re.finditer(r'^(?:extern\s+)?((?:const\s+)?(?:struct\s+)?\w+(?:\s*\*)?)\s*\b(\w+)\s*\(([^(){};]*)\)\s*[;{]', t, re.M):
        def kind(s, named):
            s = re.sub(r'\b(const|register|volatile)\b', '', s); s = re.sub(r'\[\d*\]\s*$', ' *', s) if '[' in s else s
            star = s.count('*'); s = s.replace('*', ' ').split()
            if named and len(s) > 1 and not (len(s) == 2 and s[0] == 'struct'): s = s[:-1]
            return kinds.get(' '.join(s) + '*' * star)
        r, name, args = m.groups()
        if name not in where or name in found: continue
        a = [kind(x, True) for x in args.split(',')] if args.strip() not in ('void', '') else []
        r = kind(r, False)
        if r is None or None in a or r in 'vmgpt' or '-' in a: continue
        found[name] = '%s %x %s %s' % (name, where[name], r, ''.join(a) or '-')
open('build/protos.txt', 'w').write('\n'.join(sorted(found.values())) + '\n')
print(len(found), 'functions')
