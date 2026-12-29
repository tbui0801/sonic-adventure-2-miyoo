"""sh4.py: a small SH-4 interpreter, enough for the disc's own code. Single precision only, as the game is; with SZ set a
move takes two floats in memory order, as the chip does (qemu swaps them)."""
import math, struct
class Stop(Exception): pass
def f32(x):
    try: return struct.unpack('<f', struct.pack('<f', x))[0]
    except OverflowError: return math.copysign(math.inf, x)
def bits(x): return struct.unpack('<I', struct.pack('<f', x))[0] if x == x else 0x7fc00000
def unbits(w): return struct.unpack('<f', struct.pack('<I', w))[0]
def s8(v): return v - 256 if v & 0x80 else v
def s16(v): return v - 65536 if v & 0x8000 else v
def s32(v): v &= 0xffffffff; return v - (1 << 32) if v & 0x80000000 else v
M = 0xffffffff
class SH4:
    def __init__(self, base, size):
        self.base, self.mem = base, bytearray(size)
        self.r = [0] * 16; self.f = [0] * 32; self.pr = self.pc = self.macl = self.mach = self.fpul = self.gbr = 0; self.t = 0; self.sz = self.fr = self.pr_mode = 0; self.count = 0
        self.wrote = None
    def at(self, a, n):
        o = (a & 0x1fffffff) - (self.base & 0x1fffffff)
        if o < 0 or o + n > len(self.mem): raise Stop('memory %08x' % a)
        if a % n: raise Stop('alignment %08x' % a)
        return o
    def ld(self, a, n): a &= M; o = self.at(a, n); return int.from_bytes(self.mem[o:o + n], 'little')
    def st(self, a, n, v): a &= M; o = self.at(a, n); self.mem[o:o + n] = (v & ((1 << 8 * n) - 1)).to_bytes(n, 'little')
    # floats are kept as their bits; a register's bank is chosen by FR
    def g(self, n): return unbits(self.f[n ^ self.fr])
    def s(self, n, v): self.f[n ^ self.fr] = bits(f32(v)) if v == v else 0x7fc00000
    def fload(self, n, a):
        if self.sz:
            k = (n & 14) + 16 * (n & 1); self.at(a & M, 8)
            self.f[k ^ self.fr] = self.ld(a, 4); self.f[(k + 1) ^ self.fr] = self.ld(a + 4, 4); return 8
        self.f[n ^ self.fr] = self.ld(a, 4); return 4
    def fstore(self, n, a):
        if self.sz:
            k = (n & 14) + 16 * (n & 1); self.at(a & M, 8)
            self.st(a, 4, self.f[k ^ self.fr]); self.st(a + 4, 4, self.f[(k + 1) ^ self.fr]); return 8
        self.st(a, 4, self.f[n ^ self.fr]); return 4
    def run(self, pc, stop, most=200000):
        self.pc = pc; self.pr = stop; self.count = 0
        while self.pc != stop:
            self.count += 1
            if self.count > most: raise Stop('too long')
            to = self.step(self.pc)
            if to is None: self.pc += 2
            else:
                target, slot = to
                if slot: self.step(self.pc + 2)
                self.pc = target & M
    def step(self, pc):
        op = self.ld(pc, 2); r = self.r; h = op >> 12; n = op >> 8 & 15; m = op >> 4 & 15; d = op & 15; b = op & 255
        if h == 0xe: r[n] = s8(b) & M; return
        if h == 7: r[n] = (r[n] + s8(b)) & M; return
        if h == 6:
            if d < 7 and d != 3:
                k = 1 << (d & 3); v = self.ld(r[m], k); v = s8(v) if k == 1 else s16(v) if k == 2 else v
                if d >= 4 and n != m: r[m] = (r[m] + k) & M
                r[n] = v & M
            elif d == 3: r[n] = r[m]
            elif d == 7: r[n] = ~r[m] & M
            elif d == 8: v = r[m]; r[n] = v & 0xffff0000 | (v & 255) << 8 | v >> 8 & 255
            elif d == 9: v = r[m]; r[n] = (v << 16 | v >> 16) & M
            elif d == 10: v = -r[m] - self.t; r[n] = v & M; self.t = int(v < 0)
            elif d == 11: r[n] = -r[m] & M
            elif d == 12: r[n] = r[m] & 255
            elif d == 13: r[n] = r[m] & 0xffff
            elif d == 14: r[n] = s8(r[m] & 255) & M
            elif d == 15: r[n] = s16(r[m] & 0xffff) & M
            return
        if h == 2:
            if d < 3: self.st(r[n], 1 << d, r[m])
            elif 4 <= d < 7: v = r[m]; r[n] = (r[n] - (1 << d - 4)) & M; self.st(r[n], 1 << d - 4, v)
            elif d == 8: self.t = int(r[n] & r[m] == 0)
            elif d == 9: r[n] &= r[m]
            elif d == 10: r[n] ^= r[m]
            elif d == 11: r[n] |= r[m]
            elif d == 13: r[n] = (r[m] << 16 | r[n] >> 16) & M
            elif d == 14: self.macl = (r[n] & 0xffff) * (r[m] & 0xffff) & M
            elif d == 15: self.macl = s16(r[n] & 0xffff) * s16(r[m] & 0xffff) & M
            else: raise Stop('op %04x at %x' % (op, pc))
            return
        if h == 3:
            a, c = r[n], r[m]
            if d == 0: self.t = int(a == c)
            elif d == 2: self.t = int(a >= c)
            elif d == 3: self.t = int(s32(a) >= s32(c))
            elif d == 6: self.t = int(a > c)
            elif d == 7: self.t = int(s32(a) > s32(c))
            elif d == 8: r[n] = (a - c) & M
            elif d == 12: r[n] = (a + c) & M
            elif d == 10: v = a - c - self.t; r[n] = v & M; self.t = int(v < 0)
            elif d == 14: v = a + c + self.t; r[n] = v & M; self.t = int(v > M)
            elif d == 5: v = a * c; self.macl = v & M; self.mach = v >> 32
            elif d == 13: v = s32(a) * s32(c); self.macl = v & M; self.mach = v >> 32 & M
            else: raise Stop('op %04x at %x' % (op, pc))
            return
        if h == 1: self.st(r[n] + d * 4, 4, r[m]); return
        if h == 5: r[n] = self.ld(r[m] + d * 4, 4); return
        if h == 9: r[n] = s16(self.ld(pc + 4 + b * 2, 2)) & M; return
        if h == 13: r[n] = self.ld((pc & ~3) + 4 + b * 4, 4); return
        if h in (10, 11):
            v = op & 0xfff; v = v - 4096 if v & 0x800 else v
            if h == 11: self.pr = pc + 4
            return pc + 4 + v * 2, True
        if h == 8:
            if n == 0: self.st(r[m] + d, 1, r[0]); return
            if n == 1: self.st(r[m] + d * 2, 2, r[0]); return
            if n == 4: r[0] = s8(self.ld(r[m] + d, 1)) & M; return
            if n == 5: r[0] = s16(self.ld(r[m] + d * 2, 2)) & M; return
            if n == 8: self.t = int(r[0] == s8(b) & M); return
            if n in (9, 11, 13, 15):
                take = self.t if n in (9, 13) else not self.t
                if take: return pc + 4 + s8(b) * 2, n > 12
                return
        if h == 12:
            if n == 7: r[0] = (pc & ~3) + 4 + b * 4; return
            if n == 8: self.t = int(r[0] & b == 0); return
            if n == 9: r[0] &= b; return
            if n == 10: r[0] ^= b; return
            if n == 11: r[0] |= b; return
        if h == 0:
            if d in (4, 5, 6): self.st(r[0] + r[n], 1 << d - 4, r[m]); return
            if d in (12, 13, 14): k = 1 << d - 12; v = self.ld(r[0] + r[m], k); r[n] = (s8(v) if k == 1 else s16(v) if k == 2 else v) & M; return
            if d == 7: self.macl = r[n] * r[m] & M; return
            if op == 0x0009 or op & 0xf0ff in (0x0083, 0x0093, 0x00a3, 0x00b3): return
            if op & 0xf0ff == 0x00c3: self.st(r[n], 4, r[0]); return
            if op == 0x000b: return self.pr, True
            if op == 0x0008: self.t = 0; return
            if op == 0x0018: self.t = 1; return
            if op & 0xf0ff == 0x0003: self.pr = pc + 4; return pc + 4 + r[n], True
            if op & 0xf0ff == 0x0023: return pc + 4 + r[n], True
            if op & 0xf0ff == 0x0029: r[n] = self.t; return
            if op & 0xf0ff == 0x000a: r[n] = self.mach; return
            if op & 0xf0ff == 0x001a: r[n] = self.macl; return
            if op & 0xf0ff == 0x002a: r[n] = self.pr; return
            if op & 0xf0ff == 0x005a: r[n] = self.fpul; return
            if op & 0xf0ff == 0x006a: r[n] = 0x40000 | self.sz << 20 | (0x200000 if self.fr else 0); return
        if h == 4:
            v = r[n]
            if b in (0x00, 0x20): self.t = v >> 31; r[n] = v << 1 & M; return
            if b == 0x01: self.t = v & 1; r[n] = v >> 1; return
            if b == 0x21: self.t = v & 1; r[n] = s32(v) >> 1 & M; return
            if b == 0x04: self.t = v >> 31; r[n] = (v << 1 | v >> 31) & M; return
            if b == 0x05: self.t = v & 1; r[n] = (v >> 1 | v << 31) & M; return
            if b == 0x24: r[n] = (v << 1 | self.t) & M; self.t = v >> 31; return
            if b == 0x25: r[n] = v >> 1 | self.t << 31; self.t = v & 1; return
            if b in (0x08, 0x18, 0x28): r[n] = v << {8: 2, 0x18: 8, 0x28: 16}[b] & M; return
            if b in (0x09, 0x19, 0x29): r[n] = v >> {9: 2, 0x19: 8, 0x29: 16}[b]; return
            if b == 0x10: r[n] = (v - 1) & M; self.t = int(r[n] == 0); return
            if b == 0x11: self.t = int(s32(v) >= 0); return
            if b == 0x15: self.t = int(s32(v) > 0); return
            if b == 0x0b: self.pr = pc + 4; return v, True
            if b == 0x2b: return v, True
            if b == 0x2a: self.pr = v; return
            if b == 0x5a: self.fpul = v; return
            if b == 0x0a: self.mach = v; return
            if b == 0x1a: self.macl = v; return
            if b in (0x02, 0x12, 0x22, 0x52): r[n] = (v - 4) & M; self.st(r[n], 4, {2: self.mach, 0x12: self.macl, 0x22: self.pr, 0x52: self.fpul}[b]); return
            if b in (0x06, 0x16, 0x26, 0x56):
                x = self.ld(v, 4); r[n] = (v + 4) & M
                if b == 0x06: self.mach = x
                elif b == 0x16: self.macl = x
                elif b == 0x26: self.pr = x
                else: self.fpul = x
                return
            if b == 0x62: r[n] = (v - 4) & M; self.st(r[n], 4, 0x40000 | self.sz << 20 | (0x200000 if self.fr else 0)); return
            if b in (0x66, 0x6a):
                x = v
                if b == 0x66: x = self.ld(v, 4); r[n] = (v + 4) & M
                self.sz = x >> 20 & 1; self.fr = 16 if x >> 21 & 1 else 0
                if x >> 19 & 1: raise Stop('double precision')
                return
            if d in (12, 13):
                c = s32(r[m])
                if c >= 0: r[n] = v << (c & 31) & M
                elif d == 12: r[n] = s32(v) >> 32 - (c & 31) & M if c & 31 else (M if v >> 31 else 0)
                else: r[n] = v >> 32 - (c & 31) if c & 31 else 0
                return
        if h == 15:
            if d in (0, 1, 2, 3, 4, 5): x, y = self.g(n), self.g(m)
            if d < 3: self.s(n, x + y if d == 0 else x - y if d == 1 else x * y); return     # a double's result, rounded once more, is the float's
            if d == 3: self.s(n, x / y if y else math.nan if x == 0 or x != x else math.copysign(math.inf, x) * math.copysign(1, y)); return
            if d == 4: self.t = int(x == y); return
            if d == 5: self.t = int(x > y); return
            if d == 6: self.fload(n, r[0] + r[m]); return
            if d == 7: self.fstore(m, r[0] + r[n]); return
            if d == 8: self.fload(n, r[m]); return
            if d == 9: r[m] = (r[m] + self.fload(n, r[m])) & M; return
            if d == 10: self.fstore(m, r[n]); return
            if d == 11: r[n] = (r[n] - (8 if self.sz else 4)) & M; self.fstore(m, r[n]); return
            if d == 12:
                if self.sz:
                    k, j = (n & 14) + 16 * (n & 1), (m & 14) + 16 * (m & 1); self.f[k ^ self.fr], self.f[(k + 1) ^ self.fr] = self.f[j ^ self.fr], self.f[(j + 1) ^ self.fr]
                else: self.f[n ^ self.fr] = self.f[m ^ self.fr]
                return
            if d == 14: self.s(n, self.g(0) * self.g(m) + self.g(n)); return
            if d == 13:
                if m == 0: self.f[n ^ self.fr] = self.fpul; return
                if m == 1: self.fpul = self.f[n ^ self.fr]; return
                if m == 2: self.s(n, float(s32(self.fpul))); return
                if m == 3:
                    x = self.g(n); self.fpul = 0x80000000 if x != x or x <= -2147483648.0 else 0x7fffffff if x >= 2147483648.0 else int(x) & M; return
                if m == 4: self.f[n ^ self.fr] ^= 0x80000000; return
                if m == 5: self.f[n ^ self.fr] &= 0x7fffffff; return
                if m == 6: x = self.g(n); self.s(n, math.sqrt(x) if x >= 0 else math.nan); return
                if m == 7: x = self.g(n); self.s(n, math.nan if x < 0 or x != x else math.inf if x == 0 else 1 / math.sqrt(x)); return
                if m == 8: self.f[n ^ self.fr] = 0; return
                if m == 9: self.f[n ^ self.fr] = 0x3f800000; return
                if m == 14: # FIPR
                    a, c = n & 12, (n & 3) * 4; self.s(a + 3, sum(self.g(a + k) * self.g(c + k) for k in range(4))); return
                if m == 15:
                    if op == 0xfbfd: self.fr ^= 16; return
                    if op == 0xf3fd: self.sz ^= 1; return
                    if op & 0x3ff == 0x1fd: # FTRV
                        v = [self.g((n & 12) + k) for k in range(4)]; x = [unbits(self.f[(16 + k) ^ self.fr]) for k in range(16)]
                        for k in range(4): self.s((n & 12) + k, sum(x[k + 4 * j] * v[j] for j in range(4)))
                        return
                    if n & 1 == 0: # FSCA
                        a = (self.fpul & 0xffff) * math.pi / 32768; self.s(n, math.sin(a)); self.s(n + 1, math.cos(a)); return
        raise Stop('op %04x at %x' % (op, pc))
