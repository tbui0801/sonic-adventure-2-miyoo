/* arm7.h: the sound chip's ARM7DI (ARMv3): part of aica.c. The driver waits in loops; a loop that comes round with nothing changed is left
 * for the rest of the tick. */
#define LOOK 6 /* passes of the idle main loop a tick: every voice seen some 130 times a second */
#ifndef ARM7_PER_SAMPLE
#define ARM7_PER_SAMPLE 80
#endif
enum { M_USR = 0x10, M_FIQ = 0x11, M_IRQ = 0x12, M_SVC = 0x13, M_ABT = 0x17, M_UND = 0x1b, M_SYS = 0x1f };
#define F_N 0x80000000u
#define F_Z 0x40000000u
#define F_C 0x20000000u
#define F_V 0x10000000u
static struct {
    uint32_t r[16];  /* r[15]: the address of the next instruction */
    uint32_t cpsr;
    uint32_t spsr[6], r13[6], r14[6]; /* by bank: user, fiq, irq, svc, abt, und */
    uint32_t low[2][5]; /* r8 to r12: of the other modes, of fiq */
    uint32_t changes; /* writes, and reads of the chip */
} cpu;
static int bank(uint32_t mode)
{
    switch (mode & 31) { case M_FIQ: return 1; case M_IRQ: return 2; case M_SVC: return 3; case M_ABT: return 4; case M_UND: return 5; default: return 0; }
}
static void set_mode(uint32_t cpsr)
{
    const int from = bank(cpu.cpsr), to = bank(cpsr);
    if (from != to) {
        cpu.r13[from] = cpu.r[13]; cpu.r14[from] = cpu.r[14];
        cpu.r[13] = cpu.r13[to]; cpu.r[14] = cpu.r14[to];
        if ((from == 1) != (to == 1)) { memcpy(cpu.low[from == 1], cpu.r + 8, 20); memcpy(cpu.r + 8, cpu.low[to == 1], 20); }
    }
    cpu.cpsr = cpsr;
}
static void trap(uint32_t mode, uint32_t at, uint32_t back, uint32_t off)
{
    const uint32_t old = cpu.cpsr;
    set_mode((old & ~31u) | mode | off);
    cpu.spsr[bank(mode)] = old;
    cpu.r[14] = back;
    cpu.r[15] = at;
}
static void arm7_reset(void) { memset(&cpu, 0, sizeof cpu); cpu.cpsr = M_SVC | 0xc0; }
static uint32_t load(uint32_t a)
{
    uint32_t v;
    a &= 0xffffff;
    if (a < 0x800000) memcpy(&v, aica_ram + (a & (AICA_RAM - 4)), 4);
    else { cpu.changes++; v = reg_read(a); }
    return a & 3 ? v >> (a & 3) * 8 | v << (32 - (a & 3) * 8) : v;
}
static uint32_t load_byte(uint32_t a)
{
    a &= 0xffffff;
    if (a < 0x800000) return aica_ram[a & (AICA_RAM - 1)];
    cpu.changes++;
    return reg_read(a) >> (a & 3) * 8 & 255;
}
static void store(uint32_t a, uint32_t v)
{
    a &= 0xffffff;
    cpu.changes++;
    if (a < 0x800000) memcpy(aica_ram + (a & (AICA_RAM - 4)), &v, 4);
    else reg_write(a, v, 0xffff);
}
static void store_byte(uint32_t a, uint32_t v)
{
    a &= 0xffffff;
    cpu.changes++;
    if (a < 0x800000) aica_ram[a & (AICA_RAM - 1)] = (uint8_t)v;
    else if (!(a & 2)) reg_write(a, (v & 255) << (a & 1) * 8, 255u << (a & 1) * 8);
}
static inline int passes(uint32_t cond)
{
    const uint32_t f = cpu.cpsr;
    int is;
    switch (cond >> 1) {
    case 0: is = f & F_Z ? 1 : 0; break;
    case 1: is = f & F_C ? 1 : 0; break;
    case 2: is = f & F_N ? 1 : 0; break;
    case 3: is = f & F_V ? 1 : 0; break;
    case 4: is = (f & (F_C | F_Z)) == F_C; break;
    case 5: is = !(f >> 31) == !(f >> 28 & 1); break;
    case 6: is = !(f & F_Z) && !(f >> 31) == !(f >> 28 & 1); break;
    default: return !(cond & 1);
    }
    return is != (int)(cond & 1);
}
/* the second operand; *carry goes in and out */
static uint32_t shifted(uint32_t op, uint32_t pc, uint32_t *carry)
{
    const uint32_t kind = op >> 5 & 3;
    uint32_t v = (op & 15) == 15 ? pc + 4 : cpu.r[op & 15], n;
    if (op & 16) {
        if ((op & 15) == 15) v += 4;
        n = cpu.r[op >> 8 & 15] & 255;
        if (!n) return v;
    } else {
        n = op >> 7 & 31;
        if (!n) {
            if (kind == 0) return v;
            if (kind == 3) { const uint32_t c = *carry; *carry = v & 1; return v >> 1 | c << 31; }
            n = 32;
        }
    }
    switch (kind) {
    case 0: *carry = n > 32 ? 0 : v >> (32 - n) & 1; return n > 31 ? 0 : v << n;
    case 1: *carry = n > 32 ? 0 : v >> (n - 1) & 1; return n > 31 ? 0 : v >> n;
    case 2: if (n > 31) { *carry = v >> 31; return (uint32_t)((int32_t)v >> 31); } *carry = v >> (n - 1) & 1; return (uint32_t)((int32_t)v >> n);
    default: n &= 31; if (!n) { *carry = v >> 31; return v; } *carry = v >> (n - 1) & 1; return v >> n | v << (32 - n);
    }
}
static inline uint32_t sum(uint32_t a, uint32_t b, uint32_t c, int flags)
{
    const uint64_t wide = (uint64_t)a + b + c;
    const uint32_t v = (uint32_t)wide;
    if (flags) cpu.cpsr = (cpu.cpsr & 0x0fffffff) | (v & F_N) | (v ? 0 : F_Z) | (wide >> 32 ? F_C : 0) | ((~(a ^ b) & (a ^ v)) >> 31 ? F_V : 0);
    return v;
}
static void compute(uint32_t op, uint32_t pc)
{
    const uint32_t rd = op >> 12 & 15, what = op >> 21 & 15, old_c = cpu.cpsr >> 29 & 1;
    const int s = op >> 20 & 1;
    uint32_t carry = old_c, b, v, a = (op >> 16 & 15) == 15 ? pc + 4 : cpu.r[op >> 16 & 15];
    int logic = 1;
    if (op & 0x2000000) {
        const uint32_t n = op >> 7 & 30;
        b = op & 255;
        if (n) { b = b >> n | b << (32 - n); carry = b >> 31; }
    } else {
        b = shifted(op, pc, &carry);
        if (op & 16 && (op >> 16 & 15) == 15) a += 4;
    }
    switch (what) {
    case 0: case 8: v = a & b; break;
    case 1: case 9: v = a ^ b; break;
    case 2: case 10: v = sum(a, ~b, 1, s); logic = 0; break;
    case 3: v = sum(b, ~a, 1, s); logic = 0; break;
    case 4: case 11: v = sum(a, b, 0, s); logic = 0; break;
    case 5: v = sum(a, b, old_c, s); logic = 0; break;
    case 6: v = sum(a, ~b, old_c, s); logic = 0; break;
    case 7: v = sum(b, ~a, old_c, s); logic = 0; break;
    case 12: v = a | b; break;
    case 13: v = b; break;
    case 14: v = a & ~b; break;
    default: v = ~b; break;
    }
    if (s && logic) cpu.cpsr = (cpu.cpsr & 0x1fffffff) | (v & F_N) | (v ? 0 : F_Z) | carry << 29;
    if (what >= 8 && what < 12) return;
    if (rd == 15) {
        cpu.r[15] = v & ~3u;
        if (s) set_mode(cpu.spsr[bank(cpu.cpsr)]);
    } else cpu.r[rd] = v;
}
static void block(uint32_t op, uint32_t pc)
{
    const uint32_t rn = op >> 16 & 15, list = op & 0xffff, n = (uint32_t)__builtin_popcount(list), base = cpu.r[rn];
    const int up = op >> 23 & 1, user = op & 0x400000 && !(op & 0x100000 && list & 0x8000);
    uint32_t a = up ? base : base - n * 4, i;
    const uint32_t end = up ? base + n * 4 : base - n * 4, mode = cpu.cpsr;
    if (!(op >> 24 & 1) == !up) a += 4;
    if (user) set_mode((mode & ~31u) | M_SYS);
    if (op & 0x100000) {
        if (op & 0x200000) cpu.r[rn] = end;
        for (i = 0; i < 16; i++) if (list >> i & 1) { const uint32_t v = load(a); a += 4; cpu.r[i] = i == 15 ? v & ~3u : v; }
        if (user) set_mode(mode);
        else if (op & 0x400000) set_mode(cpu.spsr[bank(cpu.cpsr)]);
    } else {
        for (i = 0; i < 16; i++) if (list >> i & 1) {
            store(a, i == 15 ? pc + 8 : cpu.r[i]);
            a += 4;
            if (op & 0x200000 && !user) cpu.r[rn] = end;
        }
        if (user) { set_mode(mode); if (op & 0x200000) cpu.r[rn] = end; }
    }
}
static void arm7_run(int budget)
{
    static uint32_t seen[16], seen_at, seen_flags, seen_changes;
    int left = budget, passes_left = LOOK;
    seen_at = ~0u;
    while (left-- > 0) {
        uint32_t op, pc;
        if (firq && !(cpu.cpsr & 0x40)) trap(M_FIQ, 0x1c, cpu.r[15] + 4, 0xc0);
        pc = cpu.r[15] & (AICA_RAM - 4);
        memcpy(&op, aica_ram + pc, 4);
        cpu.r[15] = pc + 4;
        pc += 4; /* as compute and the others take it: r15 reads as 8 past the instruction, pc + 4 */
        if (op >> 28 != 14 && !passes(op >> 28)) continue;
        switch (op >> 25 & 7) {
        case 0:
            if ((op & 0x0fc000f0) == 0x90) {
                const uint32_t v = cpu.r[op & 15] * cpu.r[op >> 8 & 15] + (op & 0x200000 ? cpu.r[op >> 12 & 15] : 0);
                cpu.r[op >> 16 & 15] = v;
                if (op & 0x100000) cpu.cpsr = (cpu.cpsr & 0x3fffffff) | (v & F_N) | (v ? 0 : F_Z);
                break;
            }
            if ((op & 0x0fb00ff0) == 0x01000090) {
                const uint32_t a = cpu.r[op >> 16 & 15], v = cpu.r[op & 15];
                if (op & 0x400000) { const uint32_t was = load_byte(a); store_byte(a, v); cpu.r[op >> 12 & 15] = was; }
                else { const uint32_t was = load(a); store(a, v); cpu.r[op >> 12 & 15] = was; }
                break;
            }
            /* fall through */
        case 1:
            if ((op & 0x01900000) == 0x01000000) { /* the status registers */
                const int saved = op >> 22 & 1;
                if (op & 0x200000) {
                    uint32_t c = 0, mask = 0, v;
                    if (op & 0x2000000) { const uint32_t n = op >> 7 & 30; v = op & 255; if (n) v = v >> n | v << (32 - n); }
                    else v = shifted(op & ~0xff0u, pc, &c);
                    if (op & 0x80000) mask |= 0xf0000000;
                    if (op & 0x10000 && (saved || (cpu.cpsr & 31) != M_USR)) mask |= 0xff;
                    if (saved) cpu.spsr[bank(cpu.cpsr)] = (cpu.spsr[bank(cpu.cpsr)] & ~mask) | (v & mask);
                    else set_mode((cpu.cpsr & ~mask) | (v & mask));
                } else cpu.r[op >> 12 & 15] = saved ? cpu.spsr[bank(cpu.cpsr)] : cpu.cpsr;
                break;
            }
            compute(op, pc);
            break;
        case 2: case 3: {
            const uint32_t rn = op >> 16 & 15, rd = op >> 12 & 15, base = rn == 15 ? pc + 4 : cpu.r[rn];
            uint32_t c = cpu.cpsr >> 29 & 1, by = op & 0x2000000 ? shifted(op & ~0x10u, pc, &c) : op & 0xfff;
            const uint32_t moved = op & 0x800000 ? base + by : base - by, a = op & 0x1000000 ? moved : base;
            if (op & 0x100000) {
                const uint32_t v = op & 0x400000 ? load_byte(a) : load(a);
                if (!(op & 0x1000000) || op & 0x200000) cpu.r[rn] = moved;
                cpu.r[rd] = rd == 15 ? v & ~3u : v;
            } else {
                const uint32_t v = rd == 15 ? pc + 8 : cpu.r[rd];
                if (op & 0x400000) store_byte(a, v); else store(a, v);
                if (!(op & 0x1000000) || op & 0x200000) cpu.r[rn] = moved;
            }
            break;
        }
        case 4: block(op, pc); break;
        case 5: {
            const int32_t by = (int32_t)(op << 8) >> 6;
            if (op & 0x1000000) cpu.r[14] = pc;
            cpu.r[15] = pc + 4 + (uint32_t)by;
            /* the driver's main loop: each pass looks at one voice of the 64 and at its flags, 28000 times a second if let. What a timer or
             * a command starts is done within a pass, however long, so only idle looks are left out */
            if (op == 0x0affffeb && pc == 0x1e4 && !--passes_left) { aica_instructions += (unsigned)(budget - left); return; }
            if (by < 0 && by > -512 && !(op & 0x1000000)) {
                if (seen_at == pc && seen_changes == cpu.changes && seen_flags == cpu.cpsr && !memcmp(seen, cpu.r, sizeof seen)) { aica_instructions += (unsigned)(budget - left); return; }
                seen_at = pc; seen_changes = cpu.changes; seen_flags = cpu.cpsr;
                memcpy(seen, cpu.r, sizeof seen);
            }
            break;
        }
        case 7: if (op & 0x1000000) trap(M_SVC, 8, pc, 0x80); break;
        }
    }
    aica_instructions += (unsigned)budget;
}
