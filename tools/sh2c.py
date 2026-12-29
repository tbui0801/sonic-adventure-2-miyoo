#!/usr/bin/env python3
"""sh2c.py IN OUT: the Dreamcast assembly in one source of the decompilation, as C.

IN is a C source whose functions have assembly bodies (#pragma inline_asm), or a .src file, which is all assembly. Every other
line of a C source stays as it is. Registers become local variables, so the compiler sees plain arithmetic. The matrix
registers (XMTRX) are SH4ZAM's software ones, shared with the C that uses them.

Calls rest on both machines passing arguments alike: whole numbers in order in R4-R7 (ARM r0-r3), floats in FR4-FR11 (s0-s7).
"""
import os, re, sys

FLOAT_CALLS = set('''atan2 atan2f asinf acosf modff ceilf floorf sinf cosf sqrtf njTan njSin njCos njUnitVector njInnerProduct
 njDetMatrix njSqrt njInvertSqrt njScalor njScalor2 njOuterProduct mesh_point_distance2 vector_length2 vector_distance
 vector_dot_from'''.split())
BRANCH = {'BT', 'BF', 'BT/S', 'BF/S', 'BRA', 'BSR', 'JSR', 'JMP', 'RTS', 'BRAF'}
DELAYED = BRANCH - {'BT', 'BF'}

class Error(Exception):
    pass

def split_args(s):
    out, depth, cur = [], 0, ''
    for c in s:
        depth += (c == '(') - (c == ')')
        if c == ',' and not depth:
            out.append(cur.strip()); cur = ''
        else:
            cur += c
    return out + [cur.strip()] if cur.strip() else out

class Unit:
    """One run of assembly: a function's body, or a whole .src file."""
    def __init__(self, text, equ, statics=()):
        self.equ, self.statics, self.syms = dict(equ), set(statics), {}
        self.items = []           # ('label', name) | ('op', op, args, line) | ('data', size, values)
        scope = ''
        for no, line in enumerate(text.split('\n'), 1):
            line = re.sub(r';.*', '', line).rstrip()
            if not line.strip():
                continue
            m = re.match(r'([?\w$]+):?(\s+|$)(.*)', line) if not line[0].isspace() else None
            if m:
                name, rest = m[1], m[3].strip()
                if rest.upper().startswith('.EQU'):
                    self.equ[name] = self.value(rest[4:].strip()); continue
                if name[0] != '?':
                    scope = name
                self.items.append(('label', self.local(name, scope)))
                line = rest
                if not line:
                    continue
            w = line.split(None, 1)
            op, args = w[0].upper(), split_args(w[1]) if len(w) > 1 else []
            args = [re.sub(r'\?\w+', lambda q: self.local(q[0], scope), a) for a in args]
            if op == '.EQU' or op in ('.IMPORT', '.EXPORT', '.SECTION', '.ALIGN', '.END', '.LINE', '.POOL', '.INCLUDE', '.GLOBAL'):
                continue
            if op.startswith('.DATA') or op.startswith('.FDATA') or op.startswith('.RES'):
                self.items.append(('data', op, args)); continue
            if op.startswith('.'):
                raise Error('directive ' + line)
            self.items.append(('op', op, args, line.strip()))
        self.labels = {x[1]: i for i, x in enumerate(self.items) if x[0] == 'label'}
        self.out, self.rets, self.pools, self.used, self.writes_x, self.calls = [], [], {}, set(), False, False

    @staticmethod
    def local(name, scope):
        return 'L_%s_%s' % (scope.lstrip('_'), name[1:]) if name[0] == '?' else name

    # ---- numbers and addresses
    def value(self, e):
        """A constant expression's value, or None where it names an address."""
        e = re.sub(r"H'([0-9A-Fa-f]+)", lambda m: str(int(m[1], 16)), e.strip().lstrip('#'))
        e = re.sub(r"B'([01]+)", lambda m: str(int(m[1], 2)), e)
        def name(m):
            if m[0] in self.equ and self.equ[m[0]] is not None:
                return str(self.equ[m[0]])
            raise KeyError(m[0])
        try:
            e = re.sub(r'[A-Za-z_$][\w$]*', name, e)
            return int(eval(e.replace('/', '//'), {'__builtins__': {}}))
        except (KeyError, SyntaxError):
            return None

    def expr(self, e):
        v = self.value(e)
        if v is not None:
            return '%#xu' % (v & 0xffffffff)
        e = e.strip().lstrip('#')
        m = re.fullmatch(r'([\w$]+)((?:[+-].+)?)', e)
        if not m:
            raise Error('expression ' + e)
        off = ''
        if m[2]:
            k = self.value('0' + m[2])
            if k is None:
                raise Error('expression ' + e)
            off = ' + %d' % k
        return '(%s%s)' % (self.sym(m[1]), off)

    def sym(self, name):
        if name in self.labels:
            i = self.labels[name]
            if self.is_data(i):
                return '(u32)%s' % self.pool(i)
            return '%du' % (0x7f000000 + self.ret(name))   # an address of code in this unit: its number
        c = name[1:] if name.startswith('_') else name
        c = {'atan2': 'atan2f', 'cos': 'cosf'}.get(c, c)   # a double is a float on the console
        if c in self.statics:
            return '(u32)&' + c
        self.syms[c] = 1
        return '(u32)sym_' + c

    def is_data(self, i):
        while i < len(self.items) and self.items[i][0] == 'label':
            i += 1
        return i < len(self.items) and self.items[i][0] == 'data'

    def ret(self, label):
        if label not in self.rets:
            self.rets.append(label)
        return self.rets.index(label) + 1

    # ---- data between the code
    def pool_words(self, i):
        out = []
        while i < len(self.items) and self.items[i][0] != 'op':
            if self.items[i][0] == 'data':
                _, op, args = self.items[i]
                for a in args:
                    out.append((op, a))
            i += 1
        return out

    def pool(self, i):
        name = 'pool_%d' % i
        if name not in self.pools:
            self.pools[name] = None
            words, half, res = [], None, False
            for op, a in self.pool_words(i):
                if op.startswith('.FDATA'):
                    words.append('{ .f = %sf }' % self.flt(a))
                elif op.startswith('.RES'):
                    res = True
                    words += ['{ 0 }'] * (-(-self.value(a) * {'L': 4, 'W': 2, 'B': 1}[op[-1]] // 4))
                elif op in ('.DATA.L', '.DATA'):
                    words.append('{ .u = %s }' % self.expr(a))
                else:
                    raise Error('data ' + op)
            self.pools[name] = (words, res)
        return name

    @staticmethod
    def flt(a):
        a = a.strip().upper().lstrip('F').lstrip("'")
        a = a.replace('D', 'E')
        return a if '.' in a or 'E' in a else a + '.0'

    def literal(self, label, size):
        words = self.pool_words(self.labels[label])
        op, a = words[0]
        if op.startswith('.FDATA'):
            return 'FBITS(%sf)' % self.flt(a)
        e = self.expr(a)
        return '(u32)(s32)(s16)%s' % e if size == 'W' else e

    # ---- operands
    def r(self, a):
        m = re.fullmatch(r'[Rr](\d+)', a)
        if not m:
            raise Error('register ' + a)
        self.used.add('r' + m[1])
        return 'r' + m[1]

    def f(self, n, bank=0):
        b = 'x' if (self.bank ^ bank) else 'f'
        self.used.add('%s%d' % (b, n))
        return '%s%d' % (b, n)

    def freg(self, a):
        m = re.fullmatch(r'(FR|DR|XD)(\d+)', a.upper())
        if not m:
            return None
        n = int(m[2])
        return [self.f(n)] if m[1] == 'FR' else [self.f(n, m[1] == 'XD'), self.f(n + 1, m[1] == 'XD')]

    def mem(self, a, size):
        """(before, address, after) of a memory operand."""
        m = re.fullmatch(r'@-([Rr]\d+)', a)
        if m:
            return '%s -= %d; ' % (self.r(m[1]), size), self.r(m[1]), ''
        m = re.fullmatch(r'@([Rr]\d+)(\+?)', a)
        if m:
            return '', self.r(m[1]), ' %s += %d;' % (self.r(m[1]), size) if m[2] else ''
        m = re.fullmatch(r'@\((.+),\s*([Rr]\d+)\)', a)
        if m:
            i = m[1].strip()
            return '', '%s + %s' % (self.r(m[2]), self.r(i) if re.fullmatch(r'[Rr]\d+', i) else self.expr(i)), ''
        return None

    # ---- instructions
    def op(self, op, a, line):
        r = self.r
        if op in ('NOP', 'PREF', 'OCBI', 'OCBWB', 'OCBP'):
            return ''
        if op == 'FSCHG':
            self.pairs ^= 1
            return ''
        if op == 'FRCHG':
            self.bank ^= 1
            return ''
        if op == 'MOVCA.L':
            _, at, _ = self.mem(a[1], 4)
            return 'ST32(%s, %s);' % (at, r(a[0]))
        if op in ('MOV.L', 'MOV.W', 'MOV.B'):
            size, k = {'L': (4, '32'), 'W': (2, '16'), 'B': (1, '8')}[op[-1]]
            src = self.mem(a[0], size)
            if src:
                pre, at, post = src
                d = r(a[1])
                if post and at == d:
                    post = ''
                return '%s%s = LD%s(%s);%s' % (pre, 'tmp', k, at, post) + ' %s = tmp;' % d if post else '%s%s = LD%s(%s);' % (pre, d, k, at)
            dst = self.mem(a[1], size)
            if dst:
                pre, at, post = dst
                if pre:
                    return 'tmp = %s; %sST%s(%s, tmp);' % (r(a[0]), pre, k, at)
                return 'ST%s(%s, %s);' % (k, at, r(a[0]))
            if a[0].startswith('#'):
                return '%s = %s;' % (r(a[1]), self.expr(a[0]))
            m = re.match(r'@?\(?([\w?$]+)', a[0])
            if m and m[1] in self.labels:
                return '%s = %s;' % (r(a[1]), self.literal(m[1], op[-1]))
            raise Error(line)
        if op == 'MOVA':
            return 'r0 = %s;%s' % (self.sym(a[0]), '' if self.used.add('r0') else '')
        if op == 'MOV':
            return '%s = %s;' % (r(a[1]), self.expr(a[0]) if a[0].startswith('#') else r(a[0]))
        if op in ('STS.L', 'STS', 'LDS.L', 'LDS'):
            reg = [x for x in a if x.upper() in ('PR', 'FPUL', 'FPSCR', 'MACL', 'MACH')][0].upper()
            v = {'PR': 'pr', 'FPUL': 'fpul', 'FPSCR': 'fpscr', 'MACL': 'macl', 'MACH': 'mach'}[reg]
            other = a[1] if a[0].upper() == reg and op[0] == 'S' else a[0]
            if op == 'STS':
                return '%s = %s;' % (r(other), v)
            if op == 'LDS':
                return '%s = %s;' % (v, r(other))
            pre, at, post = self.mem(other, 4)
            return '%sST32(%s, %s);' % (pre, at, v) if op == 'STS.L' else '%s = LD32(%s);%s' % (v, at, post)
        if op in ('FMOV', 'FMOV.S'):
            # between FSCHGs the chip moves pairs, whatever the name written: FRn is DRn there, or XD(n-1) for an odd n
            if self.pairs:
                a = [re.sub(r'(?i)^FR(\d+)$', lambda m: ('XD%d' if int(m[1]) & 1 else 'DR%d') % (int(m[1]) & ~1), x) for x in a]
            elif any(re.match(r'(?i)(DR|XD)\d', x) for x in a):
                sys.stderr.write('%s: a pair moved outside FSCHG: %s\n' % (getattr(self, 'name', '?'), line))
            s, d = self.freg(a[0]), self.freg(a[1])
            if d and d[0][0] == 'x': self.writes_x = True
            if s and d:
                if len(s) == 2:
                    return '{ float p = %s, q = %s; %s = p; %s = q; }' % (s[0], s[1], d[0], d[1])
                if d[0][0] == 'x': self.writes_x = True
                return '%s = %s;' % (d[0], s[0])
            if d:
                n = len(d)
                pre, at, post = self.mem(a[0], 4 * n)
                return pre + ' '.join('%s = LDF(%s + %d);' % (x, at, 4 * i) for i, x in enumerate(d)) + post
            n = len(s)
            pre, at, post = self.mem(a[1], 4 * n)
            return pre + ' '.join('STF(%s + %d, %s);' % (at, 4 * i, x) for i, x in enumerate(s))
        if op == 'FLDI0': return '%s = 0.0f;' % self.freg(a[0])[0]
        if op == 'FLDI1': return '%s = 1.0f;' % self.freg(a[0])[0]
        two = {'FADD': '+=', 'FSUB': '-=', 'FMUL': '*=', 'FDIV': '/='}
        if op in two:
            return '%s %s %s;' % (self.freg(a[1])[0], two[op], self.freg(a[0])[0])
        if op == 'FMAC':
            return '%s += %s * %s;' % (self.freg(a[2])[0], self.freg(a[0])[0], self.freg(a[1])[0])
        if op == 'FNEG': return '%s = -%s;' % ((self.freg(a[0])[0],) * 2)
        if op == 'FABS': return '%s = __builtin_fabsf(%s);' % ((self.freg(a[0])[0],) * 2)
        if op == 'FSQRT': return '%s = __builtin_sqrtf(%s);' % ((self.freg(a[0])[0],) * 2)
        if op == 'FSRRA': return '%s = sh_fsrra(%s);' % ((self.freg(a[0])[0],) * 2)
        if op == 'FCMP/GT': return 't = %s > %s;' % (self.freg(a[1])[0], self.freg(a[0])[0])
        if op == 'FCMP/EQ': return 't = %s == %s;' % (self.freg(a[1])[0], self.freg(a[0])[0])
        if op == 'FLDS': return 'fpul = FBITS(%s);' % self.freg(a[0])[0]
        if op == 'FSTS': return '%s = BITSF(fpul);' % self.freg(a[1])[0]
        if op == 'FLOAT': return '%s = (float)(s32)fpul;' % self.freg(a[1])[0]
        if op == 'FTRC': return 'fpul = (u32)sh_ftrc(%s);' % self.freg(a[0])[0]
        if op == 'FSCA':
            d = self.freg(a[1])
            return 'sh_fsca(fpul, &%s, &%s);' % (d[0], d[1])
        if op == 'FIPR':
            m, n = int(a[0][2:]), int(a[1][2:])
            return '%s = %s;' % (self.f(n + 3), ' + '.join('%s * %s' % (self.f(m + i), self.f(n + i)) for i in range(4)))
        if op == 'FTRV':
            n = int(a[1][2:])
            v = [self.f(n + i) for i in range(4)]
            rows = [' + '.join('%s * %s' % (self.f(4 * c + k, 1), 'abcd'[c]) for c in range(4)) for k in range(4)]
            return '{ const float a = %s, b = %s, c = %s, d = %s; ' % tuple(v) + ' '.join('%s = %s;' % (v[k], rows[k]) for k in range(4)) + ' }'
        if op in ('ADD', 'SUB', 'AND', 'OR', 'XOR'):
            return '%s %s= %s;' % (r(a[1]), {'ADD': '+', 'SUB': '-', 'AND': '&', 'OR': '|', 'XOR': '^'}[op], self.expr(a[0]) if a[0][0] == '#' else r(a[0]))
        if op == 'ADDC': return '{ const u64 s = (u64)%s + %s + t; %s = (u32)s; t = (u32)(s >> 32); }' % (r(a[1]), r(a[0]), r(a[1]))
        if op == 'NEG': return '%s = -%s;' % (r(a[1]), r(a[0]))
        if op == 'NOT': return '%s = ~%s;' % (r(a[1]), r(a[0]))
        if op == 'MUL.L': return 'macl = %s * %s;' % (r(a[0]), r(a[1]))
        if op == 'DT': return 't = --%s == 0;' % r(a[0])
        if op == 'MOVT': return '%s = t;' % r(a[0])
        if op == 'TST': return 't = (%s & %s) == 0;' % (r(a[1]), self.expr(a[0]) if a[0][0] == '#' else r(a[0]))
        if op.startswith('CMP/'):
            k = op[4:]
            if k == 'PZ': return 't = (s32)%s >= 0;' % r(a[0])
            if k == 'PL': return 't = (s32)%s > 0;' % r(a[0])
            m = self.expr(a[0]) if a[0][0] == '#' else r(a[0])
            c, cast = {'EQ': ('==', ''), 'GE': ('>=', '(s32)'), 'GT': ('>', '(s32)'), 'HS': ('>=', ''), 'HI': ('>', '')}[k]
            return 't = %s%s %s %s%s;' % (cast, r(a[1]), c, cast, m)
        m = re.fullmatch(r'(SHLL|SHLR)(2|8|16)', op)
        if m: return '%s %s= %s;' % (r(a[0]), '<<' if m[1] == 'SHLL' else '>>', m[2])
        if op in ('SHLL', 'SHAL'): return '{ t = %s >> 31; %s <<= 1; }' % ((r(a[0]),) * 2)
        if op == 'SHLR': return '{ t = %s & 1; %s >>= 1; }' % ((r(a[0]),) * 2)
        if op == 'SHAR': return '{ t = %s & 1; %s = (u32)((s32)%s >> 1); }' % ((r(a[0]),) * 3)
        if op == 'ROTR': return '{ t = %s & 1; %s = (%s >> 1) | (t << 31); }' % ((r(a[0]),) * 3)
        if op == 'ROTL': return '{ t = %s >> 31; %s = (%s << 1) | t; }' % ((r(a[0]),) * 3)
        if op == 'ROTCL': return '{ const u32 c = %s >> 31; %s = (%s << 1) | t; t = c; }' % ((r(a[0]),) * 3)
        if op == 'ROTCR': return '{ const u32 c = %s & 1; %s = (%s >> 1) | (t << 31); t = c; }' % ((r(a[0]),) * 3)
        if op == 'SHLD': return '%s = sh_shld(%s, (s32)%s);' % (r(a[1]), r(a[1]), r(a[0]))
        if op == 'SHAD': return '%s = sh_shad(%s, (s32)%s);' % (r(a[1]), r(a[1]), r(a[0]))
        if op.startswith('EXT'):
            return '%s = (u32)%s%s;' % (r(a[1]), {'EXTU.B': '(u8)', 'EXTU.W': '(u16)', 'EXTS.B': '(s32)(s8)', 'EXTS.W': '(s32)(s16)'}[op], r(a[0]))
        raise Error('no ' + line)

    def known(self, i, reg):
        """The symbol that reg holds at instruction i, where the lines just above say so."""
        for j in range(i - 1, max(-1, i - 40), -1):
            it = self.items[j]
            if it[0] == 'label':
                return None
            if it[0] != 'op' or it[1] in ('NOP',):
                continue
            if it[1] in ('BRA', 'RTS', 'JMP'):
                return None
            if it[2] and it[2][-1].upper() == reg.upper() and not it[1].startswith(('CMP', 'TST', 'FMOV', 'STS')):
                if it[1] == 'MOV.L' and it[2][0].startswith('#'):
                    return it[2][0][1:]
                if it[1] == 'MOV.L' and it[2][0] in self.labels:
                    ws = self.pool_words(self.labels[it[2][0]])
                    return ws[0][1] if ws and self.value(ws[0][1]) is None else None
                return None
        return None

    def call(self, i, reg, target):
        """A call of a function outside, or a jump into this unit."""
        self.calls = True
        name = self.known(i, reg)
        if name and name in self.labels:
            k = 'after_%d' % i
            return 'pr = %d; goto %s; %s:;' % (self.ret(k), name, k)
        c = (name or '').lstrip('_') if name else None
        real = name[1:] if name and name.startswith('_') else name
        save = 'XF_STORE(); ' if self.writes_x else ''
        kind = 'float' if real in FLOAT_CALLS else 'u32'
        if not name:
            # which function is not plain from the lines above: what the register is ever loaded with must agree
            loads = [it[2][0][1:].lstrip('_') for it in self.items if it[0] == 'op' and it[1] == 'MOV.L' and it[2] and it[2][-1].upper() == reg.upper()
                     and it[2][0].startswith('#_')]
            floats = [n in FLOAT_CALLS for n in loads]
            if floats and all(floats): kind = 'float'
            elif any(floats) or not loads: sys.stderr.write('%s: a call through %s, taken for an integer one: %s\n' % (getattr(self, 'name', '?'), reg, loads))
        got = 'f0' if kind == 'float' else 'r0'
        self.used.add(got)
        for n in range(4): self.used.add('r%d' % (4 + n))
        for n in range(8): self.used.add('f%d' % (4 + n))
        inner = ''
        if not name and self.rets:
            pass
        return '%s%s = ((%s (*)(u32, u32, u32, u32, float, float, float, float, float, float, float, float))%s)(r4, r5, r6, r7, f4, f5, f6, f7, f8, f9, f10, f11); XF_LOAD();' % (save, got, kind, target)

    def modes(self):
        """The float modes at each label, followed from where the code branches to it: one reached only from below cannot be read off the lines above."""
        at = {it[1]: i for i, it in enumerate(self.items) if it[0] == 'label'}
        got, seen, todo = {}, set(), [(0, 0, 0)]
        while todo:
            i, bank, pairs = todo.pop()
            while i < len(self.items) and i not in seen:
                seen.add(i); it = self.items[i]
                if it[0] == 'label':
                    got.setdefault(it[1], (bank, pairs))
                    if self.is_data(i): break
                elif it[0] != 'op': break
                else:
                    op, slot = it[1], None
                    if op in DELAYED:
                        j = i + 1
                        while j < len(self.items) and self.items[j][0] == 'label': j += 1
                        slot = self.items[j][1]
                    for o in (op, slot):
                        bank ^= o == 'FRCHG'; pairs ^= o == 'FSCHG'
                    if op in ('BT', 'BF', 'BT/S', 'BF/S', 'BRA', 'BSR') and it[2][0] in at: todo.append((at[it[2][0]], bank, pairs))
                    if op in ('BRA', 'RTS', 'JMP', 'BRAF'): break
                    if slot: i = j
                i += 1
            if not todo:   # the next function of the file
                todo += [(k, 0, 0) for k, it in enumerate(self.items) if it[0] == 'label' and k not in seen][:1]
        return got

    def run(self):
        # does it write the matrix registers? (decides where they go back)
        bank = 0
        for it in self.items:
            if it[0] != 'op': continue
            if it[1] == 'FRCHG': bank ^= 1; self.writes_x = True
            if it[1].startswith('FMOV') and it[2][-1].upper().startswith('XD'): self.writes_x = True
        modes = self.modes()
        state, self.bank, self.pairs, live, i = {}, 0, 0, True, 0
        while i < len(self.items):
            it = self.items[i]
            if it[0] == 'label':
                n = it[1]
                if self.is_data(i): live = False; i += 1; continue
                if not live: self.bank, self.pairs = state.get(n) or modes.get(n, (0, 0))
                elif n in state and state[n] != (self.bank, self.pairs): raise Error('float modes differ at ' + n)
                state[n] = (self.bank, self.pairs); live = True
                self.out.append('%s:;' % n)
            elif it[0] == 'op':
                _, op, a, line = it
                if op not in BRANCH:
                    self.out.append('    ' + self.op(op, a, line))
                else:
                    slot = ''
                    if op in DELAYED:
                        j = i + 1
                        while self.items[j][0] == 'label': j += 1   # a label on the slot: others come in there too
                        if self.items[j][1] in BRANCH or self.items[j][0] != 'op': raise Error('delay slot of ' + line)
                        slot = self.op(*self.items[j][1:])
                        shared = j != i + 1
                        if shared and op in ('JSR', 'BSR'): raise Error('label in the delay slot of a call')
                    here = i
                    if op in DELAYED and not shared: i = j
                    if op in ('BT/S', 'BF/S') and shared:
                        self.goto(state, a[0])
                        self.out.append('    if (%s) { %s goto %s; }' % ('t' if op[1] == 'T' else '!t', slot, a[0])); i += 1; continue
                    if op in ('BT', 'BF', 'BT/S', 'BF/S'):
                        c = 't' if op[1] == 'T' else '!t'
                        self.goto(state, a[0])
                        self.out.append('    { const u32 taken = %s; %s if (taken) goto %s; }' % (c, slot, a[0]) if slot else '    if (%s) goto %s;' % (c, a[0]))
                    elif op == 'BRA':
                        self.out.append('    %s goto %s;' % (slot, a[0])) ; self.goto(state, a[0]); live = False
                    elif op == 'BSR':
                        k = 'after_%d' % i
                        if a[0] in self.labels:
                            self.goto(state, a[0])
                            self.out.append('    %s pr = %d; goto %s; %s:;' % (slot, self.ret(k), a[0], k))
                        else:
                            self.items[here] = ('op', 'NOP', [], ''); save = self.known
                            self.known = lambda *_: a[0]
                            self.out.append('    %s %s' % (slot, self.call(here, 'R0', self.sym(a[0])))); self.known = save
                    elif op in ('JSR', 'JMP'):
                        reg = a[0].lstrip('@')
                        self.out.append('    { const u32 fn = %s; %s target = fn; }' % (self.r(reg), slot))
                        inner = self.known(here, reg)
                        if op == 'JSR':
                            self.out.append('    ' + (self.call(here, reg, 'target') if inner or not self.inner_targets() else self.either(i)))
                        elif inner and inner in self.labels:
                            self.out.append('    goto %s;' % inner); live = False
                        else:
                            self.out.append('    %s goto done;' % self.call(here, reg, 'target')); live = False
                    elif op == 'RTS':
                        self.out.append('    %s goto ret;' % slot); live = False
                    else:
                        raise Error('no ' + line)
            i += 1

    def inner_targets(self):
        """Labels of this unit whose address the code takes."""
        out = set()
        for it in self.items:
            if it[0] == 'op' and it[1] == 'MOV.L' and it[2][0].startswith('#') and it[2][0][1:] in self.labels: out.add(it[2][0][1:])
        return sorted(out)

    def either(self, i):
        k = 'after_%d' % i
        s = 'if (target >= 0x7f000000u && target < 0x7f001000u) { pr = %d; switch (target - 0x7f000000u) {' % self.ret(k)
        for l in self.inner_targets(): s += ' case %d: goto %s;' % (self.ret(l), l)
        return s + ' } } ' + self.call(0, 'R99', 'target') + ' %s:;' % k

    def goto(self, state, label):
        if label not in self.labels: raise Error('no label ' + label)
        if state.setdefault(label, (self.bank, self.pairs)) != (self.bank, self.pairs): raise Error('float modes differ at ' + label)

    def body(self, params, ret, stack_args=(), entry=None):
        """The C of the function's body. params: (register, C expression) pairs. ret: 'u32', 'float' or None."""
        uses_x = any(v[0] == 'x' for v in self.used)
        L = ['{']
        regs = sorted({v for v in self.used if v[0] == 'r'} | {p for p, _ in params if p[0] == 'r'} | {'r15'} | ({'r0'} if ret == 'u32' else set()), key=lambda v: int(v[1:]))
        fl = sorted({v for v in self.used if v[0] == 'f'} | {p for p, _ in params if p[0] == 'f'} | ({'f0'} if ret == 'float' else set()), key=lambda v: int(v[1:]))
        L.append('    u32 stack[%d]; u32 t = 0, pr = 0, fpul = 0, fpscr = 0, macl = 0, mach = 0, tmp = 0, target = 0;' % (128 + len(stack_args)))
        L.append('    u32 %s;' % ', '.join('%s = 0' % v for v in regs))
        if fl: L.append('    float %s;' % ', '.join('%s = 0' % v for v in fl))
        if uses_x:
            L.append('    float *const xf = sh_xf(); float %s;' % ', '.join('x%d' % i for i in range(16)))
            L.append('#define XF_LOAD() (%s)' % ', '.join('x%d = xf[%d]' % (i, i) for i in range(16)))
            L.append('#define XF_STORE() (%s)' % ', '.join('xf[%d] = x%d' % (i, i) for i in range(16)))
            L.append('    XF_LOAD();')
        else:
            L += ['#define XF_LOAD() ((void)0)', '#define XF_STORE() ((void)0)']
        L.append('    r15 = (u32)&stack[128]; (void)t; (void)pr; (void)fpul; (void)fpscr; (void)macl; (void)mach; (void)tmp; (void)target;')
        for i, e in enumerate(stack_args): L.append('    stack[%d] = %s;' % (128 + i, e))
        for p, e in params: L.append('    %s = %s;' % (p, e))
        if entry: L.append('    goto %s;' % entry)
        L += self.out
        inner = [(k + 1, l) for k, l in enumerate(self.rets) if l.startswith('after_')]
        L.append('ret: __attribute__((unused));')
        if inner:
            L.append('    switch (pr) {' + ''.join(' case %d: goto %s;' % x for x in inner) + ' default: break; }')
        L.append('done: __attribute__((unused));')
        if self.writes_x and uses_x: L.append('    XF_STORE();')
        L += ['#undef XF_LOAD', '#undef XF_STORE']
        if ret: L.append('    return %s;' % ('f0' if ret == 'float' else 'r0'))
        return L + ['}']

    def head(self):
        out = ['extern char sym_%s[] __asm__("%s");' % (s, s) for s in sorted(self.syms)]
        for n, (words, res) in sorted(self.pools.items()):
            out.append('static %sunion word %s[%d] = { %s };' % ('' if res else 'const ', n, max(1, len(words)), ', '.join(words)))
        return out

# a jump through a table, by hand: specular_power's exponents
OVERRIDE = {'specular_power': '''
    static const float e[17] = { 0, .5f, 1, 1.5f, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128 };
    int k = (unsigned int)step > 16 ? 16 : step; float v = 1, b = value;
    if (k == 1) return __builtin_sqrtf(value);
    if (k == 3) return value * __builtin_sqrtf(value);
    for (int n = (int)e[k]; n; n >>= 1, b *= b) if (n & 1) v *= b;
    return v;'''}

def strip_comments(s):
    return re.sub(r'/\*.*?\*/', ' ', s, flags=re.S)

def resolve(text, on=('DREAMCAST', 'NONMATCHING')):
    """The text with the two switches' #ifdefs settled, both on, so that C is taken wherever the port has some."""
    out, stack = [], []
    for l in text.split('\n'):
        m = re.match(r'\s*#\s*(ifdef|ifndef|if|else|elif|endif)\b\s*(.*)', l)
        if m:
            k, c = m[1], strip_comments(m[2]).strip()
            if k in ('ifdef', 'ifndef', 'if'):
                t = None
                if k != 'if': t = (c in on) == (k == 'ifdef') if c in on else None
                else:
                    e = re.sub(r'defined\s*\(?\s*(\w+)\s*\)?', lambda q: '1' if q[1] in on else q[0], c)
                    if re.fullmatch(r'[\s!10&|()]+', e): t = bool(eval(e.replace('&&', ' and ').replace('||', ' or ').replace('!', ' not ')))
                stack.append(t)
                if t is not None: continue
            elif k == 'endif':
                if stack.pop() is not None: continue
            elif k == 'else' and stack[-1] is not None:
                stack[-1] = not stack[-1]; continue
        if all(x is not False for x in stack): out.append(l)
    return '\n'.join(out)

def translate_c(text, path):
    """A C source with assembly bodies."""
    text = resolve(text)
    names = re.findall(r'#pragma inline_asm\s*\(([\w\s,]+)\)', text)
    names = [n.strip() for g in names for n in g.split(',')]
    statics = set(re.findall(r'^static [^;{=()]*?(\w+)\s*(?:\[[^\]]*\]\s*)?(?:=|;|\()', text, re.M))
    done, k = [], 0
    for n in names:
        m = re.search(r'^((?:static\s+)?[A-Za-z_][\w \t\*\n]*?)\b' + n + r'\s*\(([^;{]*?)\)\s*\n\{\n(.*?)\n\}', text, re.M | re.S)
        if not m: raise Error('no body of ' + n)
        if not re.search(r'^\s+[A-Z][A-Z0-9/.]+(\s+[?@#A-Z0-9(-]|\s*$)', m[3], re.M): continue
        if n in OVERRIDE: text = text[:m.start(3)] + OVERRIDE[n] + text[m.end(3):]; continue
        u = Unit(m[3], {}, statics)
        u.run()
        params, stack, ni, nf = [], [], 4, 4
        plist = strip_comments(m[2])
        for p in (split_args(plist) if plist.strip() != 'void' else []):
            q = re.search(r'(\w+)\s*(\[[^\]]*\])*$', p)
            if '(*' in p.replace(' ', ''): q = re.search(r'\(\s*\*\s*(\w+)', p)
            v = q[1]
            if re.match(r'(const\s+)?(Float|float|Double|double)\s+\w+$', p):
                if nf < 12: params.append(('f%d' % nf, v)); nf += 1
                else: raise Error('too many floats')
            elif ni < 8: params.append(('r%d' % ni, '(u32)(%s)' % v)); ni += 1
            else: stack.append('(u32)(%s)' % v)
        t = m[1].replace('static', '').strip()
        ret = None if t == 'void' or re.fullmatch(r'(Void|void)', t) else 'float' if t in ('Float', 'float') else 'u32'
        body = u.body(params, ret, stack)
        if ret == 'u32' : body = [re.sub(r'^    return r0;$', '    return (%s)r0;' % t, l) for l in body]
        pre = [re.sub(r'\bpool_', 'pool%d_' % k, l) for l in u.head()]
        body = [re.sub(r'\bpool_', 'pool%d_' % k, l) for l in body]
        fun = '\n'.join(pre) + '\n#undef ' + n + '\n' + text[m.start():m.start(3) - 2] + '\n'.join(body)
        text = text[:m.start()] + fun + text[m.end():]
        k += 1
    text = re.sub(r'^#pragma inline_asm.*$', '', text, flags=re.M)
    return '#include "sh4c.h"\n' + text

def translate_src(text, path, equ):
    u = Unit(text, equ)
    exports = [e.strip() for g in re.findall(r'^\s+\.EXPORT\s+(.*)$', text, re.M) for e in re.sub(r';.*', '', g).split(',')]
    exports = [e for e in exports if e in u.labels and e != '_njMemCopySQ']
    code = [e for e in exports if not u.is_data(u.labels[e])]
    u.run()
    for e in exports:
        if e not in code: u.pool(u.labels[e])
    params = [('r%d' % (4 + i), 'a[%d]' % i) for i in range(4)] + [('f%d' % (4 + i), 'b[%d]' % i) for i in range(8)]
    L = ['/* made from %s by sh2c.py */' % path, '#include "sh4c.h"'] 
    body = u.body(params, None)
    # the unit runs as one function; entry picks where it starts, and both kinds of result come back
    sw = '    switch (entry) {' + ''.join(' case %d: goto %s;' % x for x in enumerate(code)) + ' }'
    at = next(i for i, l in enumerate(body) if l in u.out)
    body.insert(at, sw)
    body[-1:] = ['    out->i = r0; out->f = f0;', '}']
    for reg in ('r0', 'f0'):
        if not any(re.match(r'    (u32|float) .*\b%s = 0' % reg, l) for l in body): body.insert(1, '    %s %s = 0;' % ('u32' if reg == 'r0' else 'float', reg))
    L += u.head()
    L += ['struct both { u32 i; float f; };', 'static void unit(int entry, const u32 *a, const float *b, struct both *out)'] + body
    for i, e in enumerate(code):
        n = e[1:]; fl = n in FLOAT_CALLS
        L.append('%s %s(u32 r4, u32 r5, u32 r6, u32 r7, float f4, float f5, float f6, float f7, float f8, float f9, float f10, float f11)\n'
                 '{ const u32 a[4] = { r4, r5, r6, r7 }; const float b[8] = { f4, f5, f6, f7, f8, f9, f10, f11 }; struct both o; unit(%d, a, b, &o); return o.%s; }'
                 % ('float' if fl else 'u32', n, i, 'f' if fl else 'i'))
    for e in exports:
        if e not in code: L.append('extern u32 out_%s[] __asm__("%s") __attribute__((alias("pool_%d")));' % (e[1:], e[1:], u.labels[e]))
    return '\n'.join(L) + '\n'

if __name__ == '__main__':
    src, dst = sys.argv[1:3]
    text = open(src, errors='replace').read()
    try:
        equ = {}
        for h in sys.argv[3:]:  # constants the assembly takes from an include file
            for m in re.finditer(r"^([\w$]+):\s+\.EQU\s+([^;\n]+)", open(h).read(), re.M):
                equ[m[1]] = Unit('', equ).value(m[2])
        out = translate_src(text, src, equ) if src.endswith('.src') else translate_c(text, src)
    except Error as e:
        sys.exit('%s: %s' % (src, e))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    open(dst, 'w').write(out)
