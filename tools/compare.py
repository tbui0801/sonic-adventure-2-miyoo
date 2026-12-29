"""compare.py [NAME...]: run functions of the disc's own SH-4 program (in sh4.py) and of this build (in qemu-arm) on the
same random inputs, and list those whose results differ. Runs inside the build container; see compare.sh."""
import math, random, re, socket, struct, subprocess, sys, time
SCRATCH, STOP, STACK = 0x0c600000, 0x0c5f0000, 0x0c7f0000
CASES = 24
protos = [l.split() for l in open('build/protos.txt')]
wanted = [a for a in sys.argv[1:] if not a.startswith('--')]
PICK = re.compile(r'^(current_matrix|direction_|turn_|vector_get|z_axis|y_axis|ground_turn|linear_|blend_|spline|vector_|matrix_|angle_|angles_|float_|point_|look_|collision_segment|camera_probe_on|mesh_point|turn_|int_power|color_|a(sin|cos|tan|tan2)f$|_in_(sin|cos|atan|pow|exp|log|log10|ceil|floor)|polygon_(distance|normal|point)'
                  r'|nj(AddVector|CalcPoint|CalcVector|CollisionCheckSS|Cos|DetMatrix|Distance|Fraction|GetMatrix|GetPlaneNormal|GetTranslation|InnerProduct|InvertMatrix|InvertSqrt|IsParalell|MultiMatrix$|OuterProduct'
                  r'|ProjectScreen|PushMatrix|PushMatrixEx|Rotate|Round|Scale|Scalor|SetMatrix|Sin|Sqrt|SubVector|Tan|Translate|UnitMatrix|UnitVector|Cnk(Hermite|Interpolates|LinearInt)))')
SKIP = {'turn_to_target', 'point_move_by_pad', 'angles_unroll', '_in_ldexps'}
picked = [p for p in protos if (p[0] in wanted if wanted else PICK.match(p[0]) and p[0] not in SKIP)]
if '--table' in sys.argv:
    picked = [p for p in protos if PICK.match(p[0])]
    print('/* made by compare.py --table */\n#include "compare.h"\n' + '\n'.join('extern char at_%s[] __asm__("%s") __attribute__((weak));' % (p[0], p[0]) for p in picked))
    print('const struct compare_entry compare_table[] = {\n' + '\n'.join('    {"%s", at_%s, \'%s\'},' % (p[0], p[0], p[2]) for p in picked) + '\n    {0, 0, 0}};')
    sys.exit()
random.seed(5)
FORMAT = '<40s6I8f16f64I'
def rot():
    a, b, c = (random.uniform(-3, 3) for _ in range(3)); s = random.choice([1, 1, 0.5, 2.0])
    ca, sa, cb, sb, cc, sc = math.cos(a), math.sin(a), math.cos(b), math.sin(b), math.cos(c), math.sin(c)
    m = [[cb * cc, cb * sc, -sb, 0], [sa * sb * cc - ca * sc, sa * sb * sc + ca * cc, sa * cb, 0], [ca * sb * cc + sa * sc, ca * sb * sc - sa * cc, ca * cb, 0]]
    return [x * s for r in m for x in r] + [random.uniform(-50, 50) for _ in range(3)] + [1.0]
def as_f(w): return struct.unpack('<f', struct.pack('<I', w))[0]
def fl(x): return struct.unpack('<I', struct.pack('<f', x))[0]
def case(p):
    ints, floats, memory, at = [], [], [0] * 64, 0
    for k in ('' if p[3] == '-' else p[3]):
        if k in 'vmgpt':
            n = {'v': 8, 'm': 16, 'g': 4, 'p': 2, 't': 16}[k]
            if k == 'm' and p[0].startswith('nj') and p[0] not in ('njGetMatrix', 'njSetMatrix', 'njMultiMatrix') and random.random() < 0.6: ints.append(0); continue
            if k == 'm': w = [fl(x) for x in rot()]
            elif k in 'gp': w = [random.randrange(65536) for _ in range(n)]
            elif k == 't': w = [0, 0] + [random.randrange(65536) for _ in range(3)] + [fl(random.uniform(-100, 100)) for _ in range(6)] + [0] * 5   # mode, ang, pos, scl
            else: w = [fl(random.uniform(-100, 100)) for _ in range(8)]
            if k == 'v' and p[0] == 'njRotate': u = [random.uniform(-1, 1) for _ in range(3)]; l = math.sqrt(sum(x * x for x in u)); w[:3] = [fl(x / l) for x in u]   # an axis one long
            memory[at:at + n] = w; ints.append(SCRATCH + at * 4); at += n
        elif k == 'f': floats.append(random.choice([random.uniform(-1, 1), random.uniform(-1, 1), random.uniform(0, 1), random.uniform(-100, 100)]))
        elif k == 'a': ints.append(random.choice([random.randrange(65536), random.randrange(-32768, 32768) & 0xffffffff, 0, 0x4000, 0x8000]))
        else: ints.append(random.choice([1, 2] if p[0] == 'njCalcPoints' else [0, 1, 2, 3, 4]) if p[3] != 'ii' and p[0] != 'color_multiply' else random.randrange(1 << 31) if 'color' in p[0] else random.randrange(6))
    ints += [0] * (6 - len(ints)); floats += [0.0] * (8 - len(floats))
    return struct.pack(FORMAT, p[0].encode(), *ints, *floats, *rot(), *memory)
cases = [(p, case(p)) for p in picked for _ in range(CASES)]
open('build/compare.in', 'wb').write(b''.join(c for _, c in cases))
if '--inputs' in sys.argv: sys.exit()

sys.path.insert(0, 'tools'); import sh4, warnings; warnings.filterwarnings('ignore')
image = open('disc/files/1ST_READ.BIN', 'rb').read(); fresh = bytearray(0x800000); fresh[0x10000:0x10000 + len(image)] = image
disc = sh4.SH4(0x0c000000, len(fresh)); where = {p[0]: int(p[1], 16) for p in protos}
theirs = []; dead = {}; begun = time.time(); last = None
for p, c in cases:
    v = struct.unpack(FORMAT, c); i, f, x, m = v[1:7], v[7:15], v[15:31], c[-256:]
    if p[0] in dead: theirs.append(None); continue
    if p[0] != last: disc.mem[:] = fresh; last = p[0]
    disc.sz = disc.fr = 0
    try:
        disc.r[4:8] = [SCRATCH + 0x1000, 16, 0, 0]; disc.r[15] = STACK; disc.run(where['njInitMatrix'], STOP)
        o = disc.at(SCRATCH, 4); disc.mem[o:o + 256] = m
        disc.r[4:8] = i[:4]; disc.r[15] = STACK; disc.st(STACK, 4, i[4]); disc.st(STACK + 4, 4, i[5])
        disc.f[4:12] = [fl(k) for k in f]; disc.f[16:32] = [fl(k) for k in x]
        disc.run(where[p[0]], STOP)
    except sh4.Stop as e: dead[p[0]] = str(e); theirs.append(None); continue
    theirs.append((disc.r[0], as_f(disc.f[disc.fr]), [as_f(disc.f[(16 + k) ^ disc.fr]) for k in range(16)], bytes(disc.mem[o:o + 256])))
print('the disc: %d calls in %.0f s' % (len(cases), time.time() - begun))
ours = open('build/compare.out', 'rb').read(); size = struct.calcsize(FORMAT)
if len(ours) != size * len(cases): print('this build stopped at', cases[len(ours) // size][0], open('build/log/compare.txt').read()[-900:])
def near(a, b, scale=1.0):
    if a == b or (a != a and b != b): return True
    if a != a or b != b or math.isinf(a) or math.isinf(b): return False
    return abs(a - b) <= 3e-4 * max(abs(a), abs(b), scale)
def words(d): return struct.unpack('<64I', d)
wrong = {}; fine = set(); absent = set()
for n, (p, c) in enumerate(cases):
    if theirs[n] is None or (n + 1) * size > len(ours): continue
    o = struct.unpack(FORMAT, ours[n * size:(n + 1) * size])
    if o[0][39]: absent.add(p[0]); continue
    t = theirs[n]; why = None
    if p[2] == 'f' and not near(o[7], t[1], 1e-3): why = 'gives %g, the disc %g' % (o[7], t[1])
    elif p[2] in 'aihH':
        a, b = o[1] & (0xffff if p[2] in 'ahH' else 0xffffffff), t[0] & (0xffff if p[2] in 'ahH' else 0xffffffff)
        d = (a - b) & 0xffff
        if a != b and not (p[2] == 'a' and min(d, 65536 - d) <= 3): why = 'gives %x, the disc %x' % (a, b)
    if not why:
        for k in range(16):
            if not near(o[15 + k], t[2][k]): why = 'matrix [%d] %g, the disc %g' % (k, o[15 + k], t[2][k]); break
    if not why:
        for k, (a, b) in enumerate(zip(o[31:], words(t[3]))):
            if a != b and not near(as_f(a), as_f(b)) and not (a < 65536 and b < 65536 and abs(a - b) <= 3): why = 'memory [%d] %g (%x), the disc %g (%x)' % (k, as_f(a), a, as_f(b), b); break
    if why: wrong.setdefault(p[0], []).append((why, c))
    else: fine.add(p[0])
names = [p[0] for p in picked]
print(len(names), 'functions:', len([n for n in names if n in fine and n not in wrong]), 'agree on all', CASES, 'inputs;', len(wrong), 'differ;', len(dead), 'the disc copy would not run alone')
kinds = {p[0]: p[3] for p in protos}
for n, w in wrong.items():
    v = struct.unpack(FORMAT, w[0][1])
    print('  %-28s %-6s %2d of %d: %s | %s | %s' % (n, kinds[n], len(w), CASES, w[0][0], ' '.join('%x' % x for x in v[1:5]), ' '.join('%.4g' % x for x in v[7:11])))
print('  not in this build:', ' '.join(sorted(absent)))
print('  not run:', ' '.join('%s (%s)' % (n, w[:110]) for n, w in dead.items()))
