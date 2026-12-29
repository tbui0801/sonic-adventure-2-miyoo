/* aica.c: the Dreamcast's sound chip: 2 MB of memory, 64 voices, three timers, and the ARM7 processor that runs the game's sound driver
 * (MANATEE.DRV, off the disc). Left out: the effects processor (reverb), the voices' filter.
 * One thread calls aica_render; the game's side writes to memory and the reset switch at any time, as on the console. */
#include <math.h>
#include <string.h>
#include "sound.h"

uint8_t aica_ram[AICA_RAM + 4] __attribute__((aligned(64)));
static uint16_t regs[0x4000 / 2]; /* 16 bits at every fourth address; kept at address / 2 */
#define REG(a) regs[(a) >> 1]
#define VOICES 64
#define TICK 32 /* samples between two looks at envelopes, timers and interrupts */

enum { EG_ATTACK, EG_DECAY1, EG_DECAY2, EG_RELEASE };
static struct voice {
    uint8_t on, state, looped, keyed;
    uint32_t at;        /* the sample it is at */
    uint32_t frac;      /* 18 bits */
    uint32_t step;
    float att;          /* of the envelope, 0 to 1023, 3/32 dB each */
    float gain[2];      /* left and right, at the end of the last tick */
    int32_t s0, s1;     /* the samples on both sides */
    int32_t quant, loop_quant, loop_s;
    uint32_t lfo;
} voices[VOICES];
static float gains[1024], attack[64], decay[64]; /* attack: what is left after a tick; decay: what a tick adds */
static uint32_t timer_count[3];
static uint32_t rng = 1;
static volatile int held = 1, start_asked; /* the ARM7's reset */
unsigned long long aica_instructions;

static void tables(void)
{
    static const float part[4] = {1.0f, 6.0f / 7, 3.0f / 4, 3.0f / 5};
    int i;
    for (i = 0; i < 1024; i++) gains[i] = i >= 1020 ? 0 : powf(10.0f, (float)i * (-3.0f / 32 / 20));
    for (i = 2; i < 64; i++) {
        const float ms = 118200.0f * part[(i - 2) & 3] / (float)(1 << ((i - 2) >> 2));
        const float tick = TICK * 1000.0f / 44100;
        decay[i] = 1024 * tick / ms;
        attack[i] = i >= 62 ? 0 : expf(-6.5f * tick / (ms / 14.6f));
    }
    attack[0] = attack[1] = 1;
}

/* ---- voices ---- */
#define V(n, a) REG((n) * 0x80 + (a))
static int rate_of(int n, int r)
{
    const int krs = V(n, 0x14) >> 10 & 15;
    int k = 2 * r;
    if (!r) return 0;
    if (krs != 15) k += 2 * (krs + (((V(n, 0x18) >> 11 & 15) ^ 8) - 8)) + (V(n, 0x18) >> 9 & 1);
    return k < 0 ? 0 : k > 63 ? 63 : k;
}
static uint32_t start_of(int n) { return (uint32_t)(V(n, 0) & 0x7f) << 16 | V(n, 4); }
static int adpcm(struct voice *v, int code)
{
    static const int16_t grow[8] = {230, 230, 230, 230, 307, 409, 512, 614};
    const int d = v->quant * (2 * (code & 7) + 1) >> 3;
    int s = v->s1 + (code & 8 ? -(d > 32767 ? 32767 : d) : d > 32767 ? 32767 : d);
    v->quant = v->quant * grow[code & 7] >> 8;
    if (v->quant < 127) v->quant = 127;
    if (v->quant > 24576) v->quant = 24576;
    return s < -32768 ? -32768 : s > 32767 ? 32767 : s;
}
static inline int fetch(struct voice *v, uint32_t start, int form, uint32_t at)
{
    switch (form) {
    case 0: return *(int16_t *)(aica_ram + ((start & ~1u) + at * 2 & (AICA_RAM - 1)));
    case 1: return (int8_t)aica_ram[start + at & (AICA_RAM - 1)] * 256;
    default: return adpcm(v, aica_ram[start + (at >> 1) & (AICA_RAM - 1)] >> (at & 1 ? 4 : 0) & 15);
    }
}
static void key_on(int n)
{
    struct voice *v = &voices[n];
    const uint32_t start = start_of(n);
    const int form = V(n, 0) >> 7 & 3;
    v->on = 1;
    v->state = EG_ATTACK;
    v->looped = 0;
    v->at = v->frac = v->lfo = 0;
    v->att = rate_of(n, V(n, 0x10) & 31) >= 62 ? 0 : 0x280;
    v->gain[0] = v->gain[1] = 0;
    v->quant = 127;
    v->s0 = v->s1 = 0;
    v->s1 = fetch(v, start, form, 0);
    v->s0 = 0;
    v->loop_quant = 127;
    v->loop_s = 0;
}
static void key_all(void)
{
    int n;
    for (n = 0; n < VOICES; n++) {
        struct voice *v = &voices[n];
        const int key = V(n, 0) >> 14 & 1;
        if (key && !v->keyed) key_on(n);
        if (!key && v->keyed && v->on) v->state = EG_RELEASE;
        v->keyed = (uint8_t)key;
    }
}
/* the wave of an LFO at a place of its cycle: 0 to 255 */
static int wave(int kind, int at)
{
    at &= 255;
    switch (kind) {
    case 0: return at;
    case 1: return at < 128 ? 255 : 0;
    case 2: return at < 128 ? at * 2 : 510 - at * 2;
    default: rng = rng * 1103515245 + 12345; return rng >> 16 & 255;
    }
}
/* envelope, pitch and volume for the next tick. 0: the voice has ended */
static int tick_voice(int n, struct voice *v, float target[2])
{
    const uint32_t mode = V(n, 0x14), decays = V(n, 0x10), lfo = V(n, 0x1c), mix = V(n, 0x24), level = V(n, 0x28), pitch = V(n, 0x18);
    float att, g;
    uint32_t step = (0x400u | (pitch & 0x3ff)) << (8 + (((pitch >> 11 & 15) ^ 8) - 8));
    switch (v->state) {
    case EG_ATTACK:
        v->att *= attack[rate_of(n, decays & 31)];
        if (v->att < 1) {
            v->att = 0;
            if (!(mode & 0x4000)) v->state = EG_DECAY1;
        }
        if (mode & 0x4000 && v->at >= V(n, 8)) v->state = EG_DECAY1;
        break;
    case EG_DECAY1:
        v->att += decay[rate_of(n, decays >> 6 & 31)];
        if (v->att >= (float)((mode >> 5 & 31) << 5)) v->state = EG_DECAY2;
        break;
    case EG_DECAY2: v->att += decay[rate_of(n, decays >> 11 & 31)]; break;
    default: v->att += decay[rate_of(n, mode & 31)]; break;
    }
    if (v->att >= 1023) { v->att = 1023; if (v->state == EG_RELEASE) return 0; }
    att = level & 0x40 ? 0 : v->att;
    att += (float)((level >> 8) << 2);
    if (lfo & 0xe7) {
        const uint32_t f = lfo >> 10 & 31, s = f >> 2, m = ~f & 3, grp = 128 >> s;
        const uint32_t per = ((grp - 1) << 2) + grp * (m + 1); /* samples for a 256th of the cycle */
        v->lfo = lfo & 0x8000 ? 0 : v->lfo + (TICK << 8) / (per ? per : 1);
        if (lfo & 7) att += (float)(wave(lfo >> 3 & 3, (int)(v->lfo >> 8)) >> (7 - (lfo & 7)));
        if (lfo & 0xe0) {
            static const float cents[8] = {0, 3.61f, 7.22f, 14.44f, 28.88f, 57.75f, 115.5f, 231.0f};
            const int w = wave(lfo >> 8 & 3, (int)(v->lfo >> 8)) - 128;
            step += (int32_t)((float)step * cents[lfo >> 5 & 7] * (float)w * (0.000577623f / 128));
        }
    }
    v->step = step;
    if (!(mix & 0xf00) || att >= 1020) { target[0] = target[1] = 0; return 1; }
    g = gains[(int)att] * gains[(15 - (mix >> 8 & 15)) << 5];
    target[0] = target[1] = g;
    if (mix & 15) target[mix & 16 ? 1 : 0] = (mix & 15) == 15 ? 0 : g * gains[(mix & 15) << 5];
    return 1;
}
static void play_voice(int n, float *out, int count)
{
    struct voice *v = &voices[n];
    const uint32_t control = V(n, 0), loop = V(n, 8), end = V(n, 0xc), start = start_of(n);
    const int form = control >> 7 & 3;
    float target[2], l = v->gain[0], r = v->gain[1], dl, dr;
    int i, silent;
    if (!tick_voice(n, v, target)) { v->on = 0; return; }
    dl = (target[0] - l) / (float)count;
    dr = (target[1] - r) / (float)count;
    silent = l == 0 && r == 0 && target[0] == 0 && target[1] == 0;
    for (i = 0; i < count; i++) {
        if (!silent) {
            const float s = (float)(v->s0 + ((v->s1 - v->s0) * (int32_t)(v->frac >> 4) >> 14));
            l += dl;
            r += dr;
            out[i * 2] += s * l;
            out[i * 2 + 1] += s * r;
        }
        v->frac += v->step;
        while (v->frac >= 1u << 18) {
            v->frac -= 1u << 18;
            v->s0 = v->s1;
            if (++v->at >= end) {
                v->looped = 1;
                if (!(control & 0x200) || loop >= end) { v->on = 0; v->att = 1023; v->state = EG_RELEASE; return; }
                v->at = loop;
                if (form == 2) { v->quant = v->loop_quant; v->s1 = v->loop_s; }
            } else if (form == 2 && v->at == loop) { v->loop_quant = v->quant; v->loop_s = v->s1; }
            v->s1 = control & 0x400 ? (int16_t)(rng = rng * 1103515245 + 12345, rng >> 16) : fetch(v, start, form, v->at);
        }
    }
    v->gain[0] = target[0];
    v->gain[1] = target[1];
}

/* ---- registers, as the ARM7 sees them ---- */
static uint32_t firq; /* the interrupt's level, 0 for none */
static void interrupts(void)
{
    const uint32_t on = REG(0x289c) & REG(0x28a0) & 0x7ff;
    int b;
    if (firq || !on) return;
    b = __builtin_ctz(on);
    if (b > 7) b = 7;
    firq = (REG(0x28a8) >> b & 1) | (REG(0x28ac) >> b & 1) << 1 | (REG(0x28b0) >> b & 1) << 2;
    REG(0x2d00) = (uint16_t)firq;
}
static uint32_t reg_read(uint32_t a)
{
    a &= 0x3ffc;
    if (a == 0x2810 || a == 0x2814) {
        const int n = REG(0x280c) >> 8 & 63;
        struct voice *v = &voices[n];
        uint32_t r;
        if (a == 0x2814) return v->on ? v->at & 0xffff : 0;
        r = (uint32_t)v->looped << 15 | (uint32_t)(v->on ? v->state : EG_RELEASE) << 13 | (v->on ? (uint32_t)v->att << 3 : 0x1fff);
        v->looped = 0;
        return r;
    }
    if (a == 0x2808) return 0x900; /* the MIDI queues are empty */
    return REG(a);
}
static void reg_write(uint32_t a, uint32_t value, uint32_t mask)
{
    uint32_t v;
    a &= 0x3ffc;
    v = (REG(a) & ~mask) | (value & mask);
    switch (a) {
    case 0x28a0: REG(a) |= value & mask & 0x20; interrupts(); return;
    case 0x28a4: REG(0x28a0) &= (uint16_t)~(value & mask); return;
    case 0x28bc: REG(0x28b8) &= (uint16_t)~(value & mask); return;
    case 0x2d04: if (value & mask & 1) { firq = 0; interrupts(); } return;
    case 0x2890: case 0x2894: case 0x2898: timer_count[(a - 0x2890) >> 2] = 0; break;
    }
    REG(a) = (uint16_t)v;
    if (a < 0x2000 && !(a & 0x7c) && v & 0x8000) { REG(a) &= 0x7fff; key_all(); }
    if (a == 0x289c) interrupts();
}
static void timers(int samples)
{
    int i;
    for (i = 0; i < 3; i++) {
        const uint32_t reg = REG(0x2890 + i * 4), shift = reg >> 8 & 7;
        uint32_t count;
        timer_count[i] += (uint32_t)samples;
        count = (reg & 255) + (timer_count[i] >> shift);
        timer_count[i] &= (1u << shift) - 1;
        if (count > 255) REG(0x28a0) |= (uint16_t)(0x40 << i);
        REG(0x2890 + i * 4) = (uint16_t)((reg & 0xff00) | (count & 255));
    }
    REG(0x28a0) |= 0x400;
    interrupts();
}

/* ---- the ARM7 ---- */
#include "arm7.h"

void aica_reset(int hold)
{
    if (hold) held = 1;
    else if (held) { start_asked = 1; __sync_synchronize(); held = 0; }
}
int aica_held(void) { return held; }
void aica_render(float *out, int frames)
{
    static int ready;
    static float left[TICK * 2];
    static int kept; /* of the last tick, not handed out yet */
    int i, n;
    if (!ready) { tables(); ready = 1; }
    while (frames > 0) {
        if (!kept) {
            float volume;
            memset(left, 0, sizeof left);
            if (held) memset(voices, 0, sizeof voices);
            else {
                if (start_asked) { start_asked = 0; memset(regs, 0, sizeof regs); firq = 0; arm7_reset(); }
                timers(TICK);
                arm7_run(TICK * ARM7_PER_SAMPLE);
                for (n = 0; n < VOICES; n++) if (voices[n].on) play_voice(n, left, TICK);
            }
            volume = gains[(15 - (REG(0x2800) & 15)) << 5];
            if (!(REG(0x2800) & 15)) volume = 0;
            for (i = 0; i < TICK * 2; i++) left[i] *= volume;
            if (REG(0x2800) & 0x8000) for (i = 0; i < TICK; i++) left[i * 2] = left[i * 2 + 1] = (left[i * 2] + left[i * 2 + 1]) * 0.5f;
            kept = TICK;
        }
        i = kept < frames ? kept : frames;
        memcpy(out, left + (TICK - kept) * 2, (size_t)i * 2 * sizeof *out);
        out += i * 2;
        frames -= i;
        kept -= i;
    }
}
int aica_voices(void) { int n, c = 0; for (n = 0; n < VOICES; n++) c += voices[n].on; return c; }
