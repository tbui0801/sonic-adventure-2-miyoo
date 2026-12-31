/* pvr.c: draws the Dreamcast graphics chip's lists in software.
 *
 * The game's own drawing code writes what the chip would read: polygon headers and vertices already on the screen, with z as
 * 1/w. The first thread reads those lists, unpacks textures, sorts (solid things near to far, see-through ones far to near) and
 * notes for each band of the screen what touches it. Then both of the Miyoo's cores draw bands, 8 pixels at a time.
 * bench/ has the first, simple renderer and compares the two.
 * Not done: modifier volumes (shadows), bump maps, bilinear filtering, the second volume's colors, fog on decal texels. */
#define _GNU_SOURCE
#include "os.h"
#include <arm_neon.h>
#include <malloc.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef W
#define W 320
#define H 240
#endif
/* text and the like, flat on the screen in front of all else, is drawn twice as fine, over the finished picture */
#define FINE_W (W * 2)
#define FINE_H (H * 2)
#define SCREEN_W 640.0f
#define SCREEN_H 480.0f
#define BAND 24
#define BANDS (H / BAND)
#define LEVELS 6

/* c: what the texel is multiplied by, b g r a, then what is added, b g r; both hold light and fog already. 1.0 is ONE */
/* px, py: the first pixel whose middle is at or after x, y. c[7]: 0 until u, v and c are filled in, which waits for a triangle that shows */
struct vertex { float x, y, z, u, v; int16_t px, py; int16_t c[8]; };
#define ONE 32700.0f
struct texture { uint32_t tex, size, from, bytes; uint32_t *at; uint32_t level[LEVELS]; uint16_t w, h; uint8_t shift_u, shift_v, levels; uint32_t last, palette_sum, texels, buried; struct texture *next; };
struct state { const struct texture *t; uint32_t isp, tsp, tex; int clip[4]; uint8_t kind, test, write, clipped, from, to, decal, flat, plain_uv, tex_alpha, fog_mode; uint32x4_t all, offset; }; /* all: the colors taken as 1; offset: whether one is added */
struct tri { uint32_t a; uint8_t b, c; uint16_t state; int16_t top, bottom; }; /* b, c: counted from a */

static _Alignas(32) uint32_t picture[W * H];
static _Alignas(32) float depth[W * H];
static const struct pvr_frame *frame;
static uint32_t now;

/* ---- textures ---- */
#define TEXTURES 1024
#define TEXTURE_BYTES (20u << 20)
#define LARGEST 128
static struct texture *textures[TEXTURES], *graves;
static uint32_t texture_bytes, decoded;
static uint32_t twist[1024];

static uint32_t argb1555(uint32_t c) { const uint32_t r = c >> 10 & 31, g = c >> 5 & 31, b = c & 31; return (c & 0x8000 ? 0xff000000u : 0) | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2); }
static uint32_t rgb565(uint32_t c) { const uint32_t r = c >> 11, g = c >> 5 & 63, b = c & 31; return 0xff000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2); }
static uint32_t argb4444(uint32_t c) { return (c >> 12) * 0x11000000u | (c >> 8 & 15) * 0x110000u | (c >> 4 & 15) * 0x1100u | (c & 15) * 0x11u; }
static uint32_t unpack(uint32_t c, int format) { return format == 0 ? argb1555(c) : format == 2 ? argb4444(c) : rgb565(c); }
static uint32_t clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v; }
static uint32_t yuv(int y, int u, int v)
{
    u -= 128; v -= 128;
    return 0xff000000u | clamp255(y + v * 11 / 8) << 16 | clamp255(y - (u * 11 + v * 22) / 32) << 8 | clamp255(y + u * 110 / 64);
}

/* out of the store; its memory only goes once no picture under way can use it (bury) */
static void release(struct texture **slot)
{
    struct texture *const t = *slot;
    if (!t) return;
    *slot = NULL;
    texture_bytes -= t->texels * 4;
    t->buried = now;
    t->next = graves;
    graves = t;
}
static void bury(void)
{
    struct texture **at = &graves, *t;
    while ((t = *at))
        if (t->buried != now) { *at = t->next; free(t->at); free(t); } else at = &t->next;
}
/* the longest unseen go first, and no more than it takes: what is behind the player is wanted again when he turns */
static void make_room(void)
{
    while (texture_bytes > TEXTURE_BYTES) {
        struct texture **oldest = NULL;
        int i;
        for (i = 0; i < TEXTURES; i++) if (textures[i] && textures[i]->last + 2 < now && (!oldest || textures[i]->last < (*oldest)->last)) oldest = &textures[i];
        if (!oldest) return;
        release(oldest);
    }
}

void pvr_texture_written(uint32_t offset, uint32_t bytes)
{
    int i;
    offset &= DC_VRAM_BYTES - 1;
    for (i = 0; i < TEXTURES; i++)
        if (textures[i] && textures[i]->from < offset + bytes && offset < textures[i]->from + textures[i]->bytes) release(&textures[i]);
}

/* a row of 16-bit texels, eight at a time; writes up to seven beyond n */
static void unpack_row(uint32_t *to, const uint16_t *from, uint32_t n, int format)
{
    uint32_t i;
    uint8x8x4_t c;
    for (i = 0; i < n; i += 8) {
        const uint16x8_t v = vld1q_u16(from + i);
        if (format == 0) {
            c.val[0] = vmovn_u16(vshlq_n_u16(v, 3)); c.val[1] = vshrn_n_u16(v, 2); c.val[2] = vshrn_n_u16(v, 7);
            c.val[3] = vreinterpret_u8_s8(vmovn_s16(vshrq_n_s16(vreinterpretq_s16_u16(v), 15)));
            c.val[1] = vsri_n_u8(c.val[1], c.val[1], 5);
        } else if (format == 2) {
            c.val[0] = vmovn_u16(vshlq_n_u16(v, 4)); c.val[1] = vmovn_u16(v); c.val[2] = vshrn_n_u16(v, 4); c.val[3] = vshrn_n_u16(v, 8);
            c.val[0] = vsri_n_u8(c.val[0], c.val[0], 4); c.val[1] = vsri_n_u8(c.val[1], c.val[1], 4); c.val[2] = vsri_n_u8(c.val[2], c.val[2], 4); c.val[3] = vsri_n_u8(c.val[3], c.val[3], 4);
            vst4_u8((uint8_t *)(to + i), c);
            continue;
        } else {
            c.val[0] = vmovn_u16(vshlq_n_u16(v, 3)); c.val[1] = vshrn_n_u16(v, 3); c.val[2] = vshrn_n_u16(v, 8); c.val[3] = vdup_n_u8(255);
            c.val[1] = vsri_n_u8(c.val[1], c.val[1], 6);
        }
        c.val[0] = vsri_n_u8(c.val[0], c.val[0], 5); c.val[2] = vsri_n_u8(c.val[2], c.val[2], 5);
        vst4_u8((uint8_t *)(to + i), c);
    }
}

/* the texel of a twiddled w x h level is at twiddled(x, y): the smaller side's bits woven, then the larger side's rest */
static uint32_t twiddled(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    const uint32_t side = w < h ? w : h;
    const uint32_t in = twist[y & (side - 1)] | twist[x & (side - 1)] << 1;
    return in + ((x / side) + (y / side)) * side * side;
}

static uint32_t palette_sum(uint32_t tex, int format)
{
    uint32_t i, n = format == 5 ? 16 : 256, first = format == 5 ? (tex >> 21 & 63) * 16 : (tex >> 25 & 3) * 256, sum = frame->palette_format & 3;
    for (i = 0; i < n; i++) sum = sum * 31 + frame->palette[first + i];
    return sum;
}

static int decode(struct texture *t)
{
    static const uint32_t mip16[11] = {6, 8, 16, 48, 176, 688, 2736, 10928, 43696, 174768, 699056};
    const uint32_t w = 8u << (t->size >> 3 & 7), h = 8u << (t->size & 7);
    const int format = (int)(t->tex >> 27 & 7), mip = (int)(t->tex >> 31), vq = (int)(t->tex >> 30 & 1), paletted = format == 5 || format == 6;
    const int plain = !paletted && (t->tex >> 26 & 1), stride = plain && (t->tex >> 25 & 1);
    const uint8_t *ram = (const uint8_t *)DC_VRAM, *at;
    uint32_t base = (t->tex & 0x1fffff) << 3, lw = w, lh = h, skip_x = 0, skip_y = 0, x, y, line, end;
    int level = 0, i;
    const uint16_t *book = (const uint16_t *)(ram + base);
    /* no more texels than the picture can show; one without smaller copies may be letters, which are drawn finer */
    const uint32_t largest = mip ? LARGEST : LARGEST * 4;
    while (lw > LARGEST || lh > LARGEST) {
        if (!mip) break;
        lw >>= 1; lh >>= 1; level++;
    }
    while (lw >> skip_x > largest) skip_x++;
    while (lh >> skip_y > largest) skip_y++;
    for (i = 0; 1u << i < lw; i++) {}
    if (vq) base += 2048;
    if (mip) { /* the levels lie smallest first */
        if (vq) base += mip16[i] / 8 + (i == 0);
        else if (format == 5) base += mip16[i] / 4;
        else if (format == 6) base += mip16[i] / 2;
        else base += mip16[i];
        if (vq) base = ((t->tex & 0x1fffff) << 3) + 2048 + (i <= 1 ? (uint32_t)i : 1 + ((1u << (2 * (i - 1))) - 1) / 3);
    }
    line = stride ? (frame->texture_control & 31) * 32 : lw;
    if (stride && !line) line = lw;
    end = base + (vq ? lw * lh / 4 : format == 5 ? lw * lh / 2 : format == 6 ? lw * lh : line * lh * 2);
    if (end > DC_VRAM_BYTES) return 0;
    t->w = (uint16_t)(lw >> skip_x);
    t->h = (uint16_t)(lh >> skip_y);
    for (t->shift_u = 0; 1u << t->shift_u < t->w; t->shift_u++) {}
    for (t->shift_v = 0; 1u << t->shift_v < t->h; t->shift_v++) {}
    t->texels = 0;
    for (t->levels = 0; t->levels < LEVELS && (!t->levels || ((t->w >> t->levels) >= 2 && (t->h >> t->levels) >= 2)); t->levels++) { t->level[t->levels] = t->texels; t->texels += (uint32_t)(t->w >> t->levels) * (t->h >> t->levels); }
    t->at = malloc(t->texels * 4 + 32);
    if (!t->at) return 0;
    texture_bytes += t->texels * 4;
    t->from = (t->tex & 0x1fffff) << 3;
    t->bytes = end - t->from;
    t->palette_sum = paletted ? palette_sum(t->tex, format) : 0;
    at = ram + base;
    if (format < 3 && !(plain && vq)) { /* the usual ones, by the row */
        static uint32_t along[1024], colors[1024 + 8];
        static uint16_t row[1024 + 8];
        const uint32_t tw = vq ? (lw >> 1 ? lw >> 1 : 1) : lw, th = vq ? (lh >> 1 ? lh >> 1 : 1) : lh;
        if (!plain) for (x = 0; x < t->w; x++) along[x] = twiddled((x << skip_x) >> vq, 0, tw, th);
        if (vq) unpack_row(colors, book, 1024, format);
        for (y = 0; y < t->h; y++) {
            const uint32_t sy = y << skip_y, down = plain ? 0 : twiddled(0, sy >> vq, tw, th);
            uint32_t *const out = t->at + y * t->w;
            if (vq) for (x = 0; x < t->w; x++) out[x] = colors[at[along[x] + down] * 4u + ((x << skip_x) & 1) * 2 + (sy & 1)];
            else {
                const uint16_t *const from = (const uint16_t *)at + (plain ? sy * line : down);
                if (plain) for (x = 0; x < t->w; x++) row[x] = from[x << skip_x]; else for (x = 0; x < t->w; x++) row[x] = from[along[x]];
                unpack_row(out, row, t->w, format); /* the next row, or the room behind the last, takes what is too much */
            }
        }
    } else for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++) {
            const uint32_t sx = x << skip_x, sy = y << skip_y;
            uint32_t c;
            if (paletted) {
                const uint32_t n = twiddled(sx, sy, lw, lh);
                const uint32_t p = format == 5 ? (t->tex >> 21 & 63) * 16 + (at[n >> 1] >> (n & 1) * 4 & 15) : (t->tex >> 25 & 3) * 256 + at[n];
                c = frame->palette[p & 1023];
                if ((frame->palette_format & 3) != 3) c = unpack(c & 0xffff, (int)(frame->palette_format & 3));
            } else if (vq) {
                const uint32_t n = at[twiddled(sx >> 1, sy >> 1, lw >> 1 ? lw >> 1 : 1, lh >> 1 ? lh >> 1 : 1)];
                const uint16_t *four = book + n * 4;
                if (format == 3) {
                    const uint16_t a = four[sy & 1], b = four[(sy & 1) + 2];
                    c = yuv((sx & 1 ? b : a) >> 8, a & 255, b & 255);
                } else c = unpack(four[(sx & 1) * 2 + (sy & 1)], format);
            } else if (plain) {
                const uint16_t *row = (const uint16_t *)at + sy * line;
                c = format == 3 ? yuv(row[sx] >> 8, row[sx & ~1u] & 255, row[sx | 1] & 255) : unpack(row[sx], format);
            } else {
                const uint16_t *all = (const uint16_t *)at;
                if (format == 3) c = yuv(all[twiddled(sx, sy, lw, lh)] >> 8, all[twiddled(sx & ~1u, sy, lw, lh)] & 255, all[twiddled(sx | 1, sy, lw, lh)] & 255);
                else c = unpack(all[twiddled(sx, sy, lw, lh)], format);
            }
            t->at[y * t->w + x] = c;
        }
    /* each level is the one before at half the size: the average of four */
    for (i = 1; i < t->levels; i++) {
        const uint32_t *in = t->at + t->level[i - 1];
        uint32_t *out = t->at + t->level[i];
        const uint32_t iw = t->w >> (i - 1), ow = t->w >> i, oh = t->h >> i;
        for (y = 0; y < oh; y++, in += iw * 2)
            for (x = 0; x < ow; x++) {
                const uint8x8_t sum = vrshrn_n_u16(vaddl_u8(vreinterpret_u8_u32(vld1_u32(in + x * 2)), vreinterpret_u8_u32(vld1_u32(in + iw + x * 2))), 1);
                *out++ = vget_lane_u32(vreinterpret_u32_u8(vrhadd_u8(sum, vreinterpret_u8_u32(vdup_lane_u32(vreinterpret_u32_u8(sum), 1)))), 0);
            }
    }
    return 1;
}

static struct texture *texture(uint32_t tex, uint32_t tsp)
{
    const uint32_t size = tsp & 63, format = tex >> 27 & 7;
    uint32_t slot = (tex * 2654435761u ^ size * 40503u) >> 22, i;
    struct texture **oldest = NULL, *t;
    if (format == 4 || format == 7) return NULL;
    for (i = 0; i < 16; i++) {
        struct texture **const at = &textures[(slot + i) & (TEXTURES - 1)];
        t = *at;
        if (t && t->tex == tex && t->size == size) {
            if (t->last != now && (format == 5 || format == 6) && palette_sum(tex, (int)format) != t->palette_sum) { release(at); oldest = at; break; }
            t->last = now;
            return t;
        }
        if (!oldest || (*oldest && (!t || t->last < (*oldest)->last))) oldest = at;
    }
    release(oldest);
    if (texture_bytes > TEXTURE_BYTES) make_room();
    if (!(t = calloc(1, sizeof *t))) return NULL;
    t->tex = tex;
    t->size = size;
    t->last = now;
    if (!decode(t)) { free(t->at); free(t); return NULL; }
    decoded++;
    return *oldest = t;
}

/* ---- this picture's things ---- */
#define MOST_VERTICES 60000
#define MOST_TRIS 60000
#define MOST_STATES 8192
enum { SOLID, PUNCH, BLEND };
#define MOST_FINE 8192
#define GRAPH 64
struct fine { struct vertex v[3]; struct tri t; };
/* one picture's, made from the lists by the first thread. Two of them, so that one can be drawn while the game works out the next */
static struct scene {
    struct vertex *vertices;
    struct state *states;
    struct tri *tris[3];               /* solid, with holes, see-through */
    uint32_t counts[3], vertex_count, state_count;
    struct { const struct tri **at; uint32_t count, room; } bands[BANDS];
    struct fine *fine;                 /* far to near */
    uint32_t fine_count, back_color, alpha_test;
    float fine_from;                   /* the depth of the farthest; -1 where one's test needs the others' depths */
    uint8_t fine_in[BANDS];            /* bands with any */
    char note[2][12], said[24];
    uint8_t graph[GRAPH];
} scenes[2], *built = &scenes[0], *drawn = &scenes[1];
static uint32_t *keys[3];
static uint32_t *shot;                 /* the whole fine picture, only for SA2_FINE_SHOTS */
struct canvas { uint32_t *pixels; float *depth; }; /* of a band, by the picture's rows */

/* the C library's fminf, fmaxf and ceilf are calls on this processor */
static inline float least(float a, float b) { return a < b ? a : b; }
static inline float most(float a, float b) { return a > b ? a : b; }
/* the first pixel whose middle is at or after v */
static inline int pixel_from(float v, int end) { int n; v -= 0.5f; if (!(v > 0)) return 0; if (v >= (float)end) return end; n = (int)v; return n + ((float)n < v); }

/* ---- pixels ---- */
static const int8_t covers[9][8] = { /* the first n of eight */
    {0}, {-1}, {-1, -1}, {-1, -1, -1}, {-1, -1, -1, -1}, {-1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1, -1, -1}};
static const float parts[9] = {0, 1.0f, 1 / 2.0f, 1 / 3.0f, 1 / 4.0f, 1 / 5.0f, 1 / 6.0f, 1 / 7.0f, 1 / 8.0f};
static const int16_t steps8[8] = {0, 1, 2, 3, 4, 5, 6, 7};
static const float steps4[8] = {0, 1, 2, 3, 4, 5, 6, 7};

static uint8x8_t factor(int f, uint8x8_t other, uint8x8_t alpha)
{
    switch (f) {
    case 0: case 7: return vdup_n_u8(0); /* the picture's alpha counts as 255 */
    case 1: case 6: return vdup_n_u8(255);
    case 2: return other;
    case 3: return vmvn_u8(other);
    case 4: return alpha;
    default: return vmvn_u8(alpha);
    }
}
static inline uint8x8_t over255(uint16x8_t v) { return vqrshrn_n_u16(vqaddq_u16(v, vshrq_n_u16(v, 8)), 8); }
static inline uint8x8_t mix(uint8x8_t a, uint8x8_t fa, uint8x8_t b, uint8x8_t fb) { return over255(vqaddq_u16(vmull_u8(a, fa), vmull_u8(b, fb))); }
/* texel * m + o for one color; m and o start at the first of the eight pixels and grow by dm and dofs */
#define LIGHT(t, n, m, dm, o, dofs, adds, k) ({ \
    int16x8_t v_ = vqrdmulhq_s16(vreinterpretq_s16_u16(vshll_n_u8(t, 7)), vmlaq_lane_s16(vdupq_lane_s16(m, n), k, dm, n)); \
    if (adds) v_ = vqaddq_s16(v_, vmlaq_lane_s16(vdupq_lane_s16(o, n), k, dofs, n)); \
    vqrshrun_n_s16(v_, 7); })
static inline int32_t fixed(float v) { return (int32_t)v; } /* vcvt: too large stays the largest */
/* the first pixel of four rows at once, as pixel_from */
static inline int32x4_t pixels_from(float32x4_t v, float32x4_t end)
{
    v = vminq_f32(vmaxq_f32(vsubq_f32(v, vdupq_n_f32(0.5f)), vdupq_n_f32(0)), end);
    const int32x4_t n = vcvtq_s32_f32(v);
    /* what is left over is 0 or more, and such floats compare as whole numbers do */
    return vsubq_s32(n, vreinterpretq_s32_u32(vcgtq_s32(vreinterpretq_s32_f32(v), vreinterpretq_s32_f32(vcvtq_f32_s32(n)))));
}
static uint32_t wrapped(int32_t t, int clamp, int flip)
{
    if (clamp) t = t < 0 ? 0 : t > 65535 ? 65535 : t;
    else if (flip && t & 0x10000) t = ~t;
    return (uint32_t)t << 16;
}

/* draw a triangle's rows from top to bottom. kind, textured, adds and simple are constants in each caller, so each gets its own loop.
 * simple: nearer or as near wins, depth is written, nothing is clipped */
static inline __attribute__((always_inline)) void fill(const struct vertex *corners, const struct canvas *to_, const struct tri *of, const struct state *s, int top, int bottom,
                                                       const int kind, const int textured, const int adds, const int simple, const int wide)
{
    const int width = wide ? FINE_W : W;
    const struct vertex *const a = &corners[of->a], *const b = a + of->b, *const c = a + of->c;
    const struct texture *const t = s->t;
    const float bx = b->x - a->x, by = b->y - a->y, cx = c->x - a->x, cy = c->y - a->y, one = 1.0f / (bx * cy - cx * by);
    const float gbx = cy * one, gcx = -by * one, gby = -cx * one, gcy = bx * one; /* d/dx = (b - a) * gbx + (c - a) * gcx */
    const float zx = (b->z - a->z) * gbx + (c->z - a->z) * gcx, zy = (b->z - a->z) * gby + (c->z - a->z) * gcy;
    const int16x8_t k = vld1q_s16(steps8);
    const float32x4_t zs0 = vmulq_n_f32(vld1q_f32(steps4), zx), zs1 = vmulq_n_f32(vld1q_f32(steps4 + 4), zx);
    const int ax = (int)a->x, ay = (int)a->y;
    int32x4_t m0, mx, my, o0 = vdupq_n_s32(0), ox = o0, oy = o0;
    float ua = 0, ux = 0, uy = 0, va = 0, vx = 0, vy = 0, far = 0;
    const struct vertex *p, *q, *r, *w;
    float sl, s1, s2;
    int y;

    {
        const float fx = (float)ax + 0.5f - a->x, fy = (float)ay + 0.5f - a->y;
        const int16x8_t ca = vld1q_s16(s->flat ? c->c : a->c);
        if (s->flat) { m0 = vshll_n_s16(vget_low_s16(ca), 16); mx = my = vdupq_n_s32(0); o0 = vshll_n_s16(vget_high_s16(ca), 16); }
        else {
            const int16x8_t cb = vld1q_s16(b->c), cc = vld1q_s16(c->c);
            float32x4_t e = vcvtq_f32_s32(vsubl_s16(vget_low_s16(cb), vget_low_s16(ca))), f = vcvtq_f32_s32(vsubl_s16(vget_low_s16(cc), vget_low_s16(ca)));
            float32x4_t dx = vmlaq_n_f32(vmulq_n_f32(e, gbx), f, gcx), dy = vmlaq_n_f32(vmulq_n_f32(e, gby), f, gcy);
            m0 = vcvtq_n_s32_f32(vmlaq_n_f32(vmlaq_n_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(ca))), dx, fx), dy, fy), 16);
            mx = vcvtq_n_s32_f32(dx, 16); my = vcvtq_n_s32_f32(dy, 16);
            if (adds) {
                e = vcvtq_f32_s32(vsubl_s16(vget_high_s16(cb), vget_high_s16(ca))); f = vcvtq_f32_s32(vsubl_s16(vget_high_s16(cc), vget_high_s16(ca)));
                dx = vmlaq_n_f32(vmulq_n_f32(e, gbx), f, gcx); dy = vmlaq_n_f32(vmulq_n_f32(e, gby), f, gcy);
                o0 = vcvtq_n_s32_f32(vmlaq_n_f32(vmlaq_n_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(ca))), dx, fx), dy, fy), 16);
                ox = vcvtq_n_s32_f32(dx, 16); oy = vcvtq_n_s32_f32(dy, 16);
            }
        }
    }
    if (textured) {
        const float ub = b->u * b->z, uc = c->u * c->z, vb = b->v * b->z, vc = c->v * c->z;
        ua = a->u * a->z; va = a->v * a->z;
        ux = ((ub - ua) * gbx + (uc - ua) * gcx) * 65536.0f; uy = ((ub - ua) * gby + (uc - ua) * gcy) * 65536.0f;
        vx = ((vb - va) * gbx + (vc - va) * gcx) * 65536.0f; vy = ((vb - va) * gby + (vc - va) * gcy) * 65536.0f;
        ua *= 65536.0f; va *= 65536.0f;
#ifndef NO_MIPS
        { /* texels a pixel are far^3 / z^3 / 2, so a smaller copy serves where z is less than far; the next, where less than far / 4^(1/3) */
            const float texels = fabsf(((b->u - a->u) * (c->v - a->v) - (c->u - a->u) * (b->v - a->v)) * one) * a->z * b->z * c->z * (float)(t->w * t->h) * 0.5f;
            union { float f; uint32_t u; } n = {.f = texels};
            n.u = n.u / 3 + 0x2a5137a0; /* its cube root, near enough */
            far = n.f;
        }
#endif
    }
    /* the edges: p top, q middle, r bottom */
    p = a; q = b; r = c;
    if (q->y < p->y) { w = p; p = q; q = w; }
    if (r->y < p->y) { w = p; p = r; r = w; }
    if (r->y < q->y) { w = q; q = r; r = w; }
    sl = r->y > p->y ? (r->x - p->x) / (r->y - p->y) : 0;
    s1 = q->y > p->y ? (q->x - p->x) / (q->y - p->y) : 0;
    s2 = r->y > q->y ? (r->x - q->x) / (r->y - q->y) : 0;

    const int16x4_t dh = vshrn_n_s32(mx, 16), eh = vshrn_n_s32(ox, 16);
    const int32x4_t mx8 = vshlq_n_s32(mx, 3), ox8 = vshlq_n_s32(ox, 3);
    /* where each row begins and ends */
    _Alignas(16) int32_t starts[BAND * 2 + 4], ends[BAND * 2 + 4];
    {
        const float32x4_t px = vdupq_n_f32(p->x), py = vdupq_n_f32(p->y), qx = vdupq_n_f32(q->x), qy = vdupq_n_f32(q->y), last = vdupq_n_f32((float)width);
        float32x4_t yy = vaddq_f32(vdupq_n_f32((float)top + 0.5f), vld1q_f32(steps4));
        for (y = 0; y < bottom - top; y += 4, yy = vaddq_f32(yy, vdupq_n_f32(4))) {
            const float32x4_t down = vsubq_f32(yy, py), below = vsubq_f32(yy, qy);
            const float32x4_t e1 = vmlaq_n_f32(px, down, sl);
            const float32x4_t e2 = vbslq_f32(vcltq_f32(below, vdupq_n_f32(0)), vmlaq_n_f32(px, down, s1), vmlaq_n_f32(qx, below, s2));
            vst1q_s32(starts + y, pixels_from(vminq_f32(e1, e2), last));
            vst1q_s32(ends + y, pixels_from(vmaxq_f32(e1, e2), last));
        }
    }
    for (y = top; y < bottom; y++) {
        const float dy = (float)y + 0.5f - a->y;
        int x0 = starts[y - top], x1 = ends[y - top], x;
        float zr, ur, vr;
        int32x4_t m, o;
        if (!simple && s->clipped) {
            if (x0 < s->clip[0] << wide) x0 = s->clip[0] << wide;
            if (x1 > s->clip[2] << wide) x1 = s->clip[2] << wide;
        }
        if (x0 >= x1) continue;
        x = x0 & ~7;
        zr = a->z + dy * zy; ur = ua + dy * uy; vr = va + dy * vy;
        m = vmlaq_n_s32(vmlaq_n_s32(m0, my, y - ay), mx, x - ax);
        o = adds ? vmlaq_n_s32(vmlaq_n_s32(o0, oy, y - ay), ox, x - ax) : o0;
        for (; x < x1; x += 8, m = vaddq_s32(m, mx8), o = adds ? vaddq_s32(o, ox8) : o) {
            const int from = x > x0 ? 0 : x0 - x, to = x1 - x > 8 ? 8 : x1 - x;
            float *const zat = (wide ? to_->depth : depth) + y * width + x;
            uint8_t *const at = (uint8_t *)((wide ? to_->pixels : picture) + y * width + x);
            const float32x4_t zb = vdupq_n_f32(zr + ((float)x + 0.5f - a->x) * zx), z0 = vaddq_f32(zb, zs0), z1 = vaddq_f32(zb, zs1);
            const float32x4_t d0 = vld1q_f32(zat), d1 = vld1q_f32(zat + 4);
            uint8x8_t in = vreinterpret_u8_s8(vbic_s8(vld1_s8(covers[to]), vld1_s8(covers[from]))), B, G, R, A = vdup_n_u8(255);
            uint32x4_t p0, p1;
            uint8x8x4_t tx, out;
            /* depths are positive, and such floats compare as whole numbers do; the compiler takes a vector of floats apart to compare it */
            const int32x4_t iz0 = vreinterpretq_s32_f32(z0), iz1 = vreinterpretq_s32_f32(z1), id0 = vreinterpretq_s32_f32(d0), id1 = vreinterpretq_s32_f32(d1);
            if (simple || s->test == 6) { p0 = vcgeq_s32(iz0, id0); p1 = vcgeq_s32(iz1, id1); }
            else switch (s->test) {
            case 0: p0 = p1 = vdupq_n_u32(0); break;
            case 1: p0 = vcltq_s32(iz0, id0); p1 = vcltq_s32(iz1, id1); break;
            case 2: p0 = vceqq_s32(iz0, id0); p1 = vceqq_s32(iz1, id1); break;
            case 3: p0 = vcleq_s32(iz0, id0); p1 = vcleq_s32(iz1, id1); break;
            case 4: p0 = vcgtq_s32(iz0, id0); p1 = vcgtq_s32(iz1, id1); break;
            case 5: p0 = vmvnq_u32(vceqq_s32(iz0, id0)); p1 = vmvnq_u32(vceqq_s32(iz1, id1)); break;
            default: p0 = p1 = vdupq_n_u32(~0u); break;
            }
            in = vand_u8(in, vmovn_u16(vcombine_u16(vmovn_u32(p0), vmovn_u32(p1))));
            if (!vget_lane_u64(vreinterpret_u64_u8(in), 0)) continue;
            if (textured) {
                _Alignas(32) uint32_t texels[8];
                const float px = (float)(x + from) + 0.5f - a->x, n = (float)(to - 1 - from), qx = px + n;
                const float za = zr + px * zx, ze = zr + qx * zx, both = 1.0f / (za * ze), wa = both * ze, we = both * za;
                const float us = (ur + px * ux) * wa, vs = (vr + px * vx) * wa;
                int32_t u = fixed(us), v = fixed(vs);
                const int32_t du = fixed(((ur + qx * ux) * we - us) * parts[to - 1 - from]), dv = fixed(((vr + qx * vx) * we - vs) * parts[to - 1 - from]);
                int level = 0, i, lu, lv;
                float edge = far;
                const uint32_t *texel;
                while (za < edge && level < t->levels - 1) { level++; edge *= 0.63f; }
                texel = t->at + t->level[level]; lu = t->shift_u - level; lv = t->shift_v - level;
                /* nothing to wrap where both ends lie in the texture */
                const int32_t ue = u + du * (to - 1 - from), ve = v + dv * (to - 1 - from);
                if (s->plain_uv || !((uint32_t)(u | v | ue | ve) >> 16)) {
                    uint32_t U = (uint32_t)u << 16, V = (uint32_t)v << 16;
                    const uint32_t dU = (uint32_t)du << 16, dV = (uint32_t)dv << 16;
                    const int su = 32 - lu, sv = 32 - lv;
                    if (to - from == 8) {
#define TEXEL(i) texels[i] = texel[V >> sv << lu | U >> su]; U += dU; V += dV;
                        TEXEL(0) TEXEL(1) TEXEL(2) TEXEL(3) TEXEL(4) TEXEL(5) TEXEL(6)
                        texels[7] = texel[V >> sv << lu | U >> su];
                    } else for (i = from; i < to; i++, U += dU, V += dV) texels[i] = texel[V >> sv << lu | U >> su];
                } else {
                    const int cu = (int)(s->tsp >> 16 & 1), cv = (int)(s->tsp >> 15 & 1), fu = (int)(s->tsp >> 18 & 1), fv = (int)(s->tsp >> 17 & 1);
                    for (i = from; i < to; i++, u += du, v += dv) texels[i] = texel[wrapped(v, cv, fv) >> (32 - lv) << lu | wrapped(u, cu, fu) >> (32 - lu)];
                }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized" /* the texels outside from..to are masked away */
                tx = vld4_u8((const uint8_t *)texels);
#pragma GCC diagnostic pop
                if (kind != SOLID && !s->tex_alpha) tx.val[3] = A;
            } else tx.val[0] = tx.val[1] = tx.val[2] = tx.val[3] = A;
            {
                const int16x4_t mh = vshrn_n_s32(m, 16), oh = vshrn_n_s32(o, 16);
                if (kind == BLEND && s->decal) {
                    const uint8x8_t white = vdup_n_u8(255);
                    const uint8x8_t ta = tx.val[3], no = vmvn_u8(ta);
                    B = mix(tx.val[0], ta, LIGHT(white, 0, mh, dh, oh, eh, 0, k), no);
                    G = mix(tx.val[1], ta, LIGHT(white, 1, mh, dh, oh, eh, 0, k), no);
                    R = mix(tx.val[2], ta, LIGHT(white, 2, mh, dh, oh, eh, 0, k), no);
                    A = LIGHT(white, 3, mh, dh, oh, eh, 0, k);
                } else {
                    if (kind != SOLID) A = LIGHT(tx.val[3], 3, mh, dh, oh, eh, 0, k);
                    if (kind == PUNCH) {
                        in = vand_u8(in, vcge_u8(A, vdup_n_u8((uint8_t)drawn->alpha_test)));
                        if (!vget_lane_u64(vreinterpret_u64_u8(in), 0)) continue;
                    }
                    B = LIGHT(tx.val[0], 0, mh, dh, oh, eh, adds, k);
                    G = LIGHT(tx.val[1], 1, mh, dh, oh, eh, adds, k);
                    R = LIGHT(tx.val[2], 2, mh, dh, oh, eh, adds, k);
                }
            }
            if (kind == BLEND || vget_lane_s64(vreinterpret_s64_u8(in), 0) != -1) {
                const uint8x8x4_t was = vld4_u8(at);
                if (kind == BLEND) {
                    B = mix(B, factor(s->from, was.val[0], A), was.val[0], factor(s->to, B, A));
                    G = mix(G, factor(s->from, was.val[1], A), was.val[1], factor(s->to, G, A));
                    R = mix(R, factor(s->from, was.val[2], A), was.val[2], factor(s->to, R, A));
                }
                B = vbsl_u8(in, B, was.val[0]); G = vbsl_u8(in, G, was.val[1]); R = vbsl_u8(in, R, was.val[2]);
            }
            out.val[0] = B; out.val[1] = G; out.val[2] = R; out.val[3] = vdup_n_u8(0);
            vst4_u8(at, out);
            if (simple || s->write) {
                const int16x8_t wide = vmovl_s8(vreinterpret_s8_u8(in));
                vst1q_f32(zat, vbslq_f32(vreinterpretq_u32_s32(vmovl_s16(vget_low_s16(wide))), z0, d0));
                vst1q_f32(zat + 4, vbslq_f32(vreinterpretq_u32_s32(vmovl_s16(vget_high_s16(wide))), z1, d1));
            }
        }
    }
}
#define FILL(name, kind, textured, adds, simple) \
    static __attribute__((noinline)) void name(const struct tri *f, const struct state *s, int top, int bottom) { fill(drawn->vertices, NULL, f, s, top, bottom, kind, textured, adds, simple, 0); }
FILL(solid_plain, SOLID, 1, 0, 1)
FILL(solid_adds, SOLID, 1, 1, 1)
FILL(solid_any, SOLID, 1, 1, 0)
FILL(solid_color, SOLID, 0, 1, 0)
FILL(punch, PUNCH, 1, 1, 0)
FILL(punch_color, PUNCH, 0, 1, 0)
FILL(blend, BLEND, 1, 1, 0)
FILL(blend_color, BLEND, 0, 1, 0)
#define FILL_FINE(name, textured) \
    static __attribute__((noinline)) void name(const struct vertex *v, const struct canvas *c, const struct tri *f, const struct state *s, int top, int bottom) { fill(v, c, f, s, top, bottom, BLEND, textured, 1, 0, 1); }
FILL_FINE(fine_blend, 1)
FILL_FINE(fine_color, 0)

/* The usual flat thing: one depth, one color, a texture mixed by its alpha, nothing in front of it. The same picture as fill's, for far less:
 * no division, and where a texel is a pixel, as in letters, eight are read at once. 0: not such a one */
static int fine_plain(const struct vertex *v, const struct canvas *to_, const struct state *s, int top, int bottom)
{
    const struct vertex *const a = v, *const b = v + 1, *const c = v + 2;
    const struct texture *const t = s->t;
    const int16x8_t ca = vld1q_s16(c->c);
    const float bx = b->x - a->x, by = b->y - a->y, cx = c->x - a->x, cy = c->y - a->y, one = 1.0f / (bx * cy - cx * by);
    const int cu = (int)(s->tsp >> 16 & 1), cv = (int)(s->tsp >> 15 & 1), fu = (int)(s->tsp >> 18 & 1), fv = (int)(s->tsp >> 17 & 1);
    const uint8x8_t full = vdup_n_u8(255);
    const int16x4_t m = vget_low_s16(ca);
    const struct vertex *p = a, *q = b, *r = c, *w;
    float ux, uy, vx, vy, texels, sl, s1, s2;
    int level = 0, lu, lv, y, direct;
    const uint32_t *texel;
    if (s->from != 4 || s->to != 5 || s->decal || (c->c[4] | c->c[5] | c->c[6])) return 0;
    if (!s->flat && (memcmp(a->c, c->c, 14) || memcmp(b->c, c->c, 14))) return 0;
    ux = ((b->u - a->u) * cy - (c->u - a->u) * by) * one; uy = ((c->u - a->u) * bx - (b->u - a->u) * cx) * one;
    vx = ((b->v - a->v) * cy - (c->v - a->v) * by) * one; vy = ((c->v - a->v) * bx - (b->v - a->v) * cx) * one;
    texels = fabsf(ux * vy - uy * vx) * (float)(t->w * t->h) * 0.5f;
    while (texels > 1 && level < t->levels - 1) { level++; texels *= 0.25f; }
    texel = t->at + t->level[level]; lu = t->shift_u - level; lv = t->shift_v - level;
    direct = vx == 0 && fabsf(ux * (float)(1 << lu) - 1) < 0.004f;
    if (q->y < p->y) { w = p; p = q; q = w; }
    if (r->y < p->y) { w = p; p = r; r = w; }
    if (r->y < q->y) { w = q; q = r; r = w; }
    sl = r->y > p->y ? (r->x - p->x) / (r->y - p->y) : 0;
    s1 = q->y > p->y ? (q->x - p->x) / (q->y - p->y) : 0;
    s2 = r->y > q->y ? (r->x - q->x) / (r->y - q->y) : 0;
    for (y = top; y < bottom; y++) {
        const float yy = (float)y + 0.5f, dy = yy - a->y;
        const float e1 = p->x + (yy - p->y) * sl, e2 = yy < q->y ? p->x + (yy - p->y) * s1 : q->x + (yy - q->y) * s2;
        int x0 = pixel_from(e1 < e2 ? e1 : e2, FINE_W), x1 = pixel_from(e1 < e2 ? e2 : e1, FINE_W), x;
        const int32_t du = fixed(ux * 65536.0f), dv = fixed(vx * 65536.0f);
        if (s->clipped) {
            if (x0 < s->clip[0] * 2) x0 = s->clip[0] * 2;
            if (x1 > s->clip[2] * 2) x1 = s->clip[2] * 2;
        }
        for (x = x0 & ~7; x < x1; x += 8) {
            const int from = x > x0 ? 0 : x0 - x, to = x1 - x > 8 ? 8 : x1 - x;
            uint8_t *const at = (uint8_t *)(to_->pixels + y * FINE_W + x);
            const uint8x8_t in = vreinterpret_u8_s8(vbic_s8(vld1_s8(covers[to]), vld1_s8(covers[from])));
            const float px = (float)(x + from) + 0.5f - a->x;
            int32_t u = fixed((a->u + px * ux + dy * uy) * 65536.0f), v0 = fixed((a->v + px * vx + dy * vy) * 65536.0f);
            _Alignas(32) uint32_t some[8];
            const uint32_t *read = some;
            uint8x8x4_t tx, was;
            uint8x8_t A;
            int i;
            if (direct) {
                const uint32_t U = wrapped(u, cu, fu) >> (32 - lu), V = wrapped(v0, cv, fv) >> (32 - lv);
                if (!(u >> 16) && from == 0 && to == 8 && U + 8 <= 1u << lu) read = texel + (V << lu) + U;
            }
            if (read == some) for (i = from; i < to; i++, u += du, v0 += dv) some[i] = texel[wrapped(v0, cv, fv) >> (32 - lv) << lu | wrapped(u, cu, fu) >> (32 - lu)];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
            tx = vld4_u8((const uint8_t *)read);
#pragma GCC diagnostic pop
#define TIMES(t, n) vqrshrun_n_s16(vqrdmulhq_lane_s16(vreinterpretq_s16_u16(vshll_n_u8(t, 7)), m, n), 7)
            A = vand_u8(TIMES(s->tex_alpha ? tx.val[3] : full, 3), in);
            if (!vget_lane_u64(vreinterpret_u64_u8(A), 0)) continue;
            tx.val[0] = TIMES(tx.val[0], 0); tx.val[1] = TIMES(tx.val[1], 1); tx.val[2] = TIMES(tx.val[2], 2);
            if (vget_lane_s64(vreinterpret_s64_u8(A), 0) != -1) {
                const uint8x8_t no = vmvn_u8(A);
                was = vld4_u8(at);
                for (i = 0; i < 3; i++) tx.val[i] = mix(tx.val[i], A, was.val[i], no);
            }
            tx.val[3] = vdup_n_u8(0);
            vst4_u8(at, tx);
        }
    }
    return 1;
}

/* ---- twice the size ---- */
static int smooth; /* 0: each pixel becomes four alike; 1: each of the four leans to its neighbors; 2: only along edges */
static inline uint32x4_t halfway(uint32x4_t a, uint32x4_t b) { return vreinterpretq_u32_u8(vrhaddq_u8(vreinterpretq_u8_u32(a), vreinterpretq_u8_u32(b))); }
static inline uint32x4_t apart(uint32x4_t a, uint32x4_t b) { return vpaddlq_u16(vpaddlq_u8(vabdq_u8(vreinterpretq_u8_u32(a), vreinterpretq_u8_u32(b)))); }
/* the corner between a and b: where these two are more like each other than like the pixel, and than either is like the one across, an edge cuts it */
static inline uint32x4_t corner(uint32x4_t e, uint32x4_t a, uint32x4_t b, uint32x4_t ab, uint32x4_t ea, uint32x4_t eb, uint32x4_t past_a, uint32x4_t past_b)
{
    const uint32x4_t cut = vandq_u32(vcltq_u32(vshlq_n_u32(ab, 1), vminq_u32(ea, eb)), vcltq_u32(ab, vminq_u32(past_a, past_b)));
    return vbslq_u32(cut, halfway(e, halfway(a, b)), e);
}
/* row y of the picture as two rows. The rows above and below it must be drawn */
static void doubled(int y, uint32_t *o0, uint32_t *o1)
{
    uint32_t row[W + 8];
    const uint32_t *const in = picture + y * W, *const above = y ? in - W : in, *const below = y < H - 1 ? in + W : in;
    int x;
    memcpy(row + 4, in, W * 4);
    row[3] = in[0]; row[W + 4] = in[W - 1];
    for (x = 0; x < W; x += 4, o0 += 8, o1 += 8) {
        const uint32x4_t e = vld1q_u32(in + x), l = vld1q_u32(row + 3 + x), r = vld1q_u32(row + 5 + x), u = vld1q_u32(above + x), d = vld1q_u32(below + x);
        uint32x4x2_t p, q;
        if (smooth == 1) {
            const uint32x4_t el = halfway(e, l), er = halfway(e, r), eu = halfway(e, u), ed = halfway(e, d);
            p = vzipq_u32(halfway(e, halfway(el, eu)), halfway(e, halfway(er, eu)));
            q = vzipq_u32(halfway(e, halfway(el, ed)), halfway(e, halfway(er, ed)));
        } else {
            const uint32x4_t lu = apart(l, u), ur = apart(u, r), rd = apart(r, d), dl = apart(d, l), el = apart(e, l), er = apart(e, r), eu = apart(e, u), ed = apart(e, d);
            p = vzipq_u32(corner(e, l, u, lu, el, eu, dl, ur), corner(e, u, r, ur, eu, er, lu, rd));
            q = vzipq_u32(corner(e, d, l, dl, ed, el, rd, lu), corner(e, r, d, rd, er, ed, ur, dl));
        }
        vst1q_u32(o0, p.val[0]); vst1q_u32(o0 + 4, p.val[1]); vst1q_u32(o1, q.val[0]); vst1q_u32(o1 + 4, q.val[1]);
    }
}

/* words of five by seven dots, each of size x size of the picture's; only the rows from first to end */
static void draw_words(uint32_t *to, int wide, const char *say, int left, int top, int size, uint32_t color, int first, int end)
{
    static const char names[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:-<>";
    static const uint8_t shapes[][7] = {{0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}, {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E}, {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, {0x00, 0x04, 0x00, 0x00, 0x04, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}, {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02}, {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08}};
    int x, y;
    for (; *say; say++, left += 6 * size) {
        const char *const at = strchr(names, *say);
        if (!at) continue;
        for (y = 0; y < 7 * size; y++) if (y + top >= first && y + top < end) for (x = 0; x < 5 * size; x++) if (shapes[at - names][y / size] >> (4 - x / size) & 1) to[(y + top) * wide + left + x] = color;
    }
}
/* the settings, on the picture at its full size, over all else */
static struct { int rows, at; char label[6][20], value[6][20]; } panel;
#define PANEL_X 90
#define PANEL_Y 190
#define ROW_H 32
static void draw_panel(uint32_t *to, int first, int end)
{
    const int high = (panel.rows + 2) * ROW_H + 16;
    int x, y, i;
    if (!panel.rows) return;
    for (y = PANEL_Y > first ? PANEL_Y : first; y < end && y < PANEL_Y + high; y++) {
        const int edge = y < PANEL_Y + 2 || y >= PANEL_Y + high - 2, chosen = y >= PANEL_Y + 8 + (panel.at + 1) * ROW_H && y < PANEL_Y + 8 + (panel.at + 2) * ROW_H;
        uint32_t *const row = to + y * FINE_W;
        for (x = PANEL_X; x < FINE_W - PANEL_X; x++) row[x] = edge || x < PANEL_X + 2 || x >= FINE_W - PANEL_X - 2 ? 0x5090ff : chosen ? 0x2050b0 : (row[x] >> 3 & 0x1f1f1f) + 0x000818;
    }
    draw_words(to, FINE_W, "SETTINGS", PANEL_X + 18, PANEL_Y + 17, 2, 0xffd040, first, end);
    for (i = 0; i < panel.rows; i++) {
        const int top = PANEL_Y + 17 + (i + 1) * ROW_H;
        const uint32_t color = i == panel.rows - 1 ? 0xa0a8b8 : 0xffffff;
        draw_words(to, FINE_W, panel.label[i], PANEL_X + 18, top, 2, color, first, end);
        draw_words(to, FINE_W, panel.value[i], FINE_W - PANEL_X - 16 - 12 * (int)strlen(panel.value[i]), top, 2, color, first, end);
    }
    draw_words(to, FINE_W, "< > CHANGE", PANEL_X + 18, PANEL_Y + 17 + (panel.rows + 1) * ROW_H, 2, 0x80b0ff, first, end);
    draw_words(to, FINE_W, "B: CLOSE", FINE_W - PANEL_X - 16 - 12 * 8, PANEL_Y + 17 + (panel.rows + 1) * ROW_H, 2, 0x80b0ff, first, end);
}

/* the band's picture at twice the size, with the flat things over it */
static void draw_fine(int n)
{
    static __thread uint32_t *room;
    const int first = n * BAND, end = first + BAND;
    struct canvas c;
    uint32_t i;
    int y, x, front;
    float32x4_t nearest = vdupq_n_f32(0);
    float before;
    if (!room && !(room = aligned_alloc(64, (size_t)FINE_W * BAND * 2 * 8))) return;
    c.pixels = room - first * 2 * FINE_W;
    c.depth = (float *)room + FINE_W * BAND * 2 - first * 2 * FINE_W;
    /* where all of them are in front of the band's picture, depth is not needed */
    for (i = (uint32_t)first * W; i < (uint32_t)end * W; i += 4) nearest = vmaxq_f32(nearest, vld1q_f32(depth + i));
    { const float32x2_t v = vpmax_f32(vget_low_f32(nearest), vget_high_f32(nearest)); before = vget_lane_f32(vpmax_f32(v, v), 0); front = drawn->fine_from >= before; }
    for (y = first; y < end; y++) {
        const uint32_t *in = picture + y * W;
        const float *din = depth + y * W;
        uint32_t *o0 = c.pixels + y * 2 * FINE_W, *o1 = o0 + FINE_W;
        float *d0 = c.depth + y * 2 * FINE_W, *d1 = d0 + FINE_W;
        if (smooth) doubled(y, o0, o1);
        if (!smooth || !front) for (x = 0; x < W; x += 4, o0 += 8, o1 += 8, d0 += 8, d1 += 8) {
            const uint32x4_t v = vld1q_u32(in + x); const uint32x4x2_t p = vzipq_u32(v, v);
            const float32x4_t d = vld1q_f32(din + x); const float32x4x2_t q = vzipq_f32(d, d);
            if (!smooth) { vst1q_u32(o0, p.val[0]); vst1q_u32(o0 + 4, p.val[1]); vst1q_u32(o1, p.val[0]); vst1q_u32(o1 + 4, p.val[1]); }
            if (!front) { vst1q_f32(d0, q.val[0]); vst1q_f32(d0 + 4, q.val[1]); vst1q_f32(d1, q.val[0]); vst1q_f32(d1 + 4, q.val[1]); }
        }
    }
    if (front) memset(c.depth + first * 2 * FINE_W, 0, (size_t)FINE_W * BAND * 2 * 4);
    for (i = 0; i < drawn->fine_count; i++) {
        const struct tri *const f = &drawn->fine[i].t;
        const struct state *const s = &drawn->states[f->state];
        int top = f->top, bottom = f->bottom;
        if (top < first * 2) top = first * 2;
        if (bottom > end * 2) bottom = end * 2;
        if (s->clipped) { if (top < s->clip[1] * 2) top = s->clip[1] * 2; if (bottom > s->clip[3] * 2) bottom = s->clip[3] * 2; }
        if (top >= bottom) continue;
        /* one in front of the picture is in front of the flat ones before it too, as they come far to near */
        if (drawn->fine_from >= 0 && drawn->fine[i].v[0].z >= before && s->t && fine_plain(drawn->fine[i].v, &c, s, top, bottom)) continue;
        (s->t ? fine_blend : fine_color)(drawn->fine[i].v, &c, f, s, top, bottom);
    }
    draw_panel(c.pixels, first * 2, end * 2);
    os_show_rows(c.pixels, FINE_W, FINE_H, first * 2, end * 2);
    if (shot) memcpy(shot + first * 2 * FINE_W, room, (size_t)FINE_W * BAND * 2 * 4);
}


/* the picture rate, at the right under the game's own signs: a number, a graph with a column for each of the last pictures, high for fast,
 * with a line at 30, and the longest wait. Only the rows from first to end */
#define NOTE_X (W - GRAPH - 6)
#define NOTE_Y 38
#define GRAPH_H 30
static void draw_letters(const char *say, int left, int top, int first, int end)
{
    static const char letters[] = "0123456789FPSMEDGOTHIN ";
    static const uint16_t shapes[] = {075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717, 074744, 075744, 074717, 057755, 074647, 065556, 074557, 075557, 072222, 055755, 072227, 065555, 0}; /* rows of three, from the top */
    int x, y;
    for (; *say; say++, left += 8) {
        const char *const at = strchr(letters, *say);
        const uint32_t shape = at ? shapes[at - letters] : 0;
        for (y = 0; y < 10; y++) if (y + top >= first && y + top < end) for (x = 0; x < 6; x++) if (shape >> (14 - y / 2 * 3 - x / 2) & 1) picture[(y + top) * W + left + x] = 0xffffff;
    }
}
/* a word at the top for a moment, when a button changed something */
static void draw_said(int first, int end)
{
    const int n = (int)strlen(drawn->said), left = (W - n * 6) / 2;
    int x, y;
    if (!n) return;
    for (y = 4 > first ? 4 : first; y < end && y < 20; y++) for (x = left - 4; x < left + n * 6 + 3; x++) picture[y * W + x] = picture[y * W + x] >> 2 & 0x3f3f3f;
    draw_words(picture, W, drawn->said, left, 9, 1, 0xffffff, first, end);
}
static void draw_note(int first, int end)
{
    const int graph = NOTE_Y + 14, last = graph + GRAPH_H + 14;
    int x, y;
    if (!drawn->note[0][0] || end <= NOTE_Y || first >= last) return;
    for (y = first > NOTE_Y ? first : NOTE_Y; y < end && y < last; y++) {
        uint32_t *const row = picture + y * W + NOTE_X;
        const int up = graph + GRAPH_H - y; /* 1 for the graph's lowest row */
        for (x = -3; x < GRAPH + 3; x++) row[x] = row[x] >> 2 & 0x3f3f3f;
        if (up < 1 || up > GRAPH_H) continue;
        if (up == 15) for (x = 0; x < GRAPH; x++) row[x] = 0x909090;
        for (x = 0; x < GRAPH; x++) {
            const int high = drawn->graph[x];
            if (up <= high) row[x] = high >= 13 ? 0x30d040 : high >= 10 ? 0xf0c020 : 0xf03020; /* 26 and more, 20 and more, fewer */
        }
    }
    draw_letters(drawn->note[0], NOTE_X, NOTE_Y + 2, first, end);
    draw_letters(drawn->note[1], NOTE_X, graph + GRAPH_H + 2, first, end);
}

/* a round's jobs: to draw each band, then to show each. The latter are empty where a band is shown as soon as it is drawn: not with smoothing, as
 * each needs a row of the next, nor where the page is not free yet. Always as many, so that a core late from the last round finds none */
#define JOBS (2 * BANDS)
static int separate;
/* not in the bench */
extern __typeof(os_page_wait) os_page_wait __attribute__((weak));
extern __typeof(os_page_busy) os_page_busy __attribute__((weak));
static void show_band(int n)
{
    if (separate && os_page_wait) os_page_wait();
    if (drawn->fine_in[n] || shot || smooth || panel.rows) draw_fine(n);
    else os_show_rows(picture, W, H, n * BAND, n * BAND + BAND);
}
static void draw_band(int n)
{
    const int first = n * BAND, end = first + BAND;
    uint32_t i;
    uint32x4_t back = vdupq_n_u32(drawn->back_color & 0xffffff);
    for (i = (uint32_t)first * W; i < (uint32_t)end * W; i += 4) { vst1q_u32(picture + i, back); vst1q_f32(depth + i, vdupq_n_f32(0)); }
    for (i = 0; i < drawn->bands[n].count; i++) {
        const struct tri *const f = drawn->bands[n].at[i];
        const struct state *const s = &drawn->states[f->state];
        const struct vertex *const a = &drawn->vertices[f->a], *const b = a + f->b, *const c = a + f->c;
        int top = f->top, bottom = f->bottom;
        if (i + 4 < drawn->bands[n].count) __builtin_prefetch(&drawn->vertices[drawn->bands[n].at[i + 4]->a]);
        if (top < first) top = first;
        if (bottom > end) bottom = end;
        if (s->clipped) { if (top < s->clip[1]) top = s->clip[1]; if (bottom > s->clip[3]) bottom = s->clip[3]; }
        if (top >= bottom) continue;
        if (s->kind == SOLID) {
            if (!s->t) solid_color(f, s, top, bottom);
            else if (s->test != 6 || !s->write || s->clipped) solid_any(f, s, top, bottom);
            else {
                /* nothing to add at any corner */
                if (!((a->c[4] | a->c[5] | a->c[6]) | (b->c[4] | b->c[5] | b->c[6]) | (c->c[4] | c->c[5] | c->c[6]))) solid_plain(f, s, top, bottom);
                else solid_adds(f, s, top, bottom);
            }
        } else if (s->kind == PUNCH) (s->t ? punch : punch_color)(f, s, top, bottom);
        else (s->t ? blend : blend_color)(f, s, top, bottom);
    }
    draw_note(first, end);
    draw_said(first, end);
    if (!separate) show_band(n);
}

/* ---- both cores ---- */
static atomic_int next_band, bands_done;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t begin = PTHREAD_COND_INITIALIZER, finished = PTHREAD_COND_INITIALIZER;
static uint32_t round_now;
static int slow = 1; /* SA2_SLOW=N, for tests: everything drawn N times, as a slower machine would take */
static atomic_int band_ready[BANDS];
/* not in the bench */
extern __typeof(os_watch_thread) os_watch_thread __attribute__((weak));
static void draw_slowly(int n)
{
    int i;
    if (n < BANDS) { for (i = 0; i < slow; i++) draw_band(n); atomic_store(&band_ready[n], 1); return; }
    if (!separate) return;
    n -= BANDS;
    for (i = n ? n - 1 : 0; i <= n + 1 && i < BANDS; i++) while (!atomic_load(&band_ready[i])) sched_yield(); /* the other core is at it */
    for (i = 0; i < slow; i++) show_band(n);
}
/* so many bands more are done. Whoever ends the last one hands the picture on, so that this waits for neither the game nor the other core */
static int ended = 1;
static void done(int bands)
{
    if (!bands || atomic_fetch_add(&bands_done, bands) + bands != JOBS) return;
    if (shot) os_show_end(shot, FINE_W, FINE_H); else os_show_end(picture, W, H);
    pthread_mutex_lock(&lock);
    ended = 1;
    pthread_cond_signal(&finished);
    pthread_mutex_unlock(&lock);
}
static void draw_bands(void)
{
    int n, did = 0;
    while ((n = atomic_fetch_add(&next_band, 1)) < JOBS) { draw_slowly(n); did++; }
    done(did);
}
static void *helper(void *unused)
{
    uint32_t seen = 0;
    (void)unused;
    if (os_watch_thread) os_watch_thread(1);
    for (;;) {
        pthread_mutex_lock(&lock);
        while (round_now == seen) pthread_cond_wait(&begin, &lock);
        seen = round_now;
        pthread_mutex_unlock(&lock);
        draw_bands();
    }
    return NULL;
}

/* ---- the lists ---- */
static float fog_scale;
static float32x4_t fog_bgr;
static float fog_of(float z)
{
    float w = z * fog_scale;
    uint32_t i, pair;
    union { float f; uint32_t u; } n;
    if (!(w >= 1.0f)) w = 1.0f;
    if (w > 255.9999f) w = 255.9999f;
    n.f = w;
    i = ((n.u >> 23) - 127) * 16 + (n.u >> 19 & 15);
    pair = frame->fog_table[i & 127];
    { const float part = (float)(n.u & 0x7ffff) * (1 / 524288.0f); return ((float)(pair >> 8 & 255) * (1 - part) + (float)(pair & 255) * part) * (1 / 255.0f); }
}

/* what the chip does to a texel, as a factor and an addition for each color. light and offset: b g r a, 0 to 255 */
static inline void shade(struct vertex *to, const struct state *s, float32x4_t light, float32x4_t offset)
{
    const float fog = s->fog_mode == 0 ? fog_of(to->z) : s->fog_mode == 1 ? vgetq_lane_f32(offset, 3) * (1 / 255.0f) : 0, clear = 1 - fog;
    const float32x4_t by = vsetq_lane_f32(ONE / 255.0f, vdupq_n_f32(clear * (ONE / 255.0f)), 3);
    const float32x4_t adds = vmlaq_n_f32(vmulq_n_f32(vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(offset), s->offset)), clear), fog_bgr, fog);
    light = vbslq_f32(s->all, vdupq_n_f32(255.0f), light);
    vst1q_s16(to->c, vcombine_s16(vmovn_s32(vcvtq_s32_f32(vmulq_f32(light, by))), vmovn_s32(vcvtq_n_s32_f32(vminq_f32(adds, vdupq_n_f32(255.0f)), 7))));
    to->c[7] = 1;
}
static inline float32x4_t packed(uint32_t c) { return vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(c)))))); }
/* four floats, a r g b, 0 to 1 */
static inline float32x4_t floats(const float *f) { const float32x4_t v = vrev64q_f32(vld1q_f32(f)); return vmulq_n_f32(vcombine_f32(vget_high_f32(v), vget_low_f32(v)), 255.0f); }
static inline float32x4_t in255(float32x4_t v) { return vminq_f32(vmaxq_f32(v, vdupq_n_f32(0)), vdupq_n_f32(255.0f)); }
static float half(uint32_t h) { union { uint32_t u; float f; } n; n.u = h << 16; return n.f; }

/* where a strip's vertices are and how they are written */
struct strip { const uint32_t *p; const struct state *s; int stride, textured, volume, color, uv16; float32x4_t face[2]; };

static void place(struct vertex *to, float x, float y, float z)
{
    static const float half2[2] = {-0.5f, -0.5f}, size[2] = {W, H};
    const float32x2_t at = vset_lane_f32(y * (H / SCREEN_H), vdup_n_f32(x * (W / SCREEN_W)), 1);
    const float32x2_t v = vmin_f32(vmax_f32(vadd_f32(at, vld1_f32(half2)), vdup_n_f32(0)), vld1_f32(size));
    int32x2_t n = vcvt_s32_f32(v);
    /* rounded down; one more where that lost something. A mask is -1 */
    n = vsub_s32(n, vreinterpret_s32_u32(vclt_s32(vreinterpret_s32_f32(vcvt_f32_s32(n)), vreinterpret_s32_f32(v))));
    vst1_f32(&to->x, at);
    to->z = z;
    vst1_lane_s32((int32_t *)(void *)&to->px, vreinterpret_s32_s16(vmovn_s32(vcombine_s32(n, n))), 0);
    to->c[7] = 0;
}

static void finish(struct vertex *to, const struct strip *t, int n)
{
    const uint32_t *const p = t->p + n * t->stride;
    const float *const f = (const float *)p;
    float32x4_t b, o = vdupq_n_f32(0);
    if (!t->textured) to->u = to->v = 0;
    else if (t->uv16) { to->u = half(p[4] >> 16); to->v = half(p[4] & 0xffff); } else { to->u = f[4]; to->v = f[5]; }
    if (t->color == 0) {
        b = packed(p[!t->textured && t->volume ? 4 : 6]);
        if (t->textured) o = packed(p[7]);
    } else if (t->color == 1) {
        b = in255(floats(f + (t->textured ? 8 : 4)));
        if (t->textured) o = in255(floats(f + 12));
    } else {
        b = in255(vsetq_lane_f32(vgetq_lane_f32(t->face[0], 3), vmulq_n_f32(t->face[0], f[!t->textured && t->volume ? 4 : 6]), 3));
        if (t->textured) o = in255(vsetq_lane_f32(0, vmulq_n_f32(t->face[1], f[7]), 3));
    }
    shade(to, t->s, b, o);
}

static inline int least_of(int a, int b, int c) { if (b < a) a = b; return c < a ? c : a; }
static inline int most_of(int a, int b, int c) { if (b > a) a = b; return c > a ? c : a; }
/* the triangle of vertices a, a + ib, a + ic, if any pixel of it can show. t fills in what is missing of its vertices; NULL: nothing is */
static inline void triangle(uint32_t ia, int ib, int ic, const struct state *s, uint32_t odd, const struct strip *t, int n)
{
    struct vertex *const a = &built->vertices[ia], *const b = a + ib, *const c = a + ic;
    const int top = least_of(a->py, b->py, c->py), bottom = most_of(a->py, b->py, c->py);
    const uint32_t cull = s->isp >> 27 & 3;
    float area;
    struct tri *to;
    union { float f; uint32_t u; } key;
    /* off the screen, or between the middles of pixels */
    if (top >= bottom || least_of(a->px, b->px, c->px) >= most_of(a->px, b->px, c->px)) return;
    area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (!(fabsf(area) > 1e-6f && fabsf(area) < 1e14f)) return;
    if (cull >= 2 && (cull == 2 ? area < 0 : area > 0) != odd) return;
    if (!(a->z > 0 && b->z > 0 && c->z > 0 && a->z + b->z + c->z < 1e30f)) return;
    if (built->counts[s->kind] == MOST_TRIS) return;
    if (t) {
        if (!a->c[7]) finish(a, t, n);
        if (!b->c[7]) finish(b, t, n + ib);
        if (!c->c[7]) finish(c, t, n + ic);
    }
    to = &built->tris[s->kind][built->counts[s->kind]];
    to->a = ia; to->b = (uint8_t)ib; to->c = (uint8_t)ic; to->state = (uint16_t)(s - built->states); to->top = (int16_t)top; to->bottom = (int16_t)bottom;
    key.f = s->kind == BLEND ? a->z + b->z + c->z : most(a->z, most(b->z, c->z));
    keys[s->kind][built->counts[s->kind]++] = key.u; /* positive floats sort as whole numbers do */
}

static void draw_list(int list)
{
    const uint32_t *p = frame->list[list], *const end = frame->end[list];
    int clip[4] = {0, 0, W, H};
    float32x4_t face[2] = {vdupq_n_f32(255.0f), vdupq_n_f32(0)};
    uint32_t control_now = 0;
    int color = 0, volume = 0;
    struct state *s = NULL;
    while (p < end) {
        const uint32_t control = p[0], type = control >> 29;
        const float *f = (const float *)p;
        if (type == 0) { p += 8; continue; }
        if (type == 1) {
            clip[0] = (int)p[4] * (W / 20); clip[1] = (int)p[5] * (H / 15); clip[2] = (int)(p[6] + 1) * (W / 20); clip[3] = (int)(p[7] + 1) * (H / 15);
            p += 8;
            continue;
        }
        if (type == 4 || type == 5) {
            const int big = type == 4 && (control >> 4 & 3) == 2 && ((control >> 2 & 3) == 3 || (control >> 6 & 3) == 3);
            uint32_t shading;
            color = (int)(control >> 4 & 3);
            volume = (control >> 6 & 3) == 3;
            control_now = control;
            if (list == 1 || list == 3) { p += 8; continue; }
            if (built->state_count == MOST_STATES) return;
            s = &built->states[built->state_count++];
            s->isp = (p[1] & ~0x03c00000u) | (control & 15) << 22; /* the chip takes these from the control word */
            s->tsp = p[2]; s->tex = p[3];
            s->t = control & 8 ? texture(s->tex, s->tsp) : NULL;
            shading = s->tsp >> 6 & 3;
            s->kind = list == 2 ? BLEND : list == 4 ? PUNCH : SOLID;
            s->test = s->kind == BLEND ? 6 : (uint8_t)(s->isp >> 29);
            s->write = s->kind != BLEND && !(s->isp >> 26 & 1);
            s->from = (uint8_t)(s->tsp >> 29); s->to = s->tsp >> 26 & 7;
            s->flat = !(s->isp >> 23 & 1);
            s->decal = s->t && shading == 2;
            s->fog_mode = s->tsp >> 22 & 3;
            s->all = vdupq_n_u32(s->t && shading == 0 ? ~0u : 0);
            s->all = vsetq_lane_u32((s->t && shading < 2) || !(s->tsp >> 20 & 1) ? ~0u : 0, s->all, 3);
            s->offset = vdupq_n_u32(s->t && s->isp >> 24 & 1 ? ~0u : 0);
            s->tex_alpha = !(s->tsp >> 19 & 1);
            s->plain_uv = !(s->tsp >> 15 & 15);
            s->clipped = (control >> 16 & 3) == 2;
            memcpy(s->clip, clip, sizeof clip);
            if (type == 5) { face[0] = packed(p[4]); face[1] = packed(p[5]); }
            else if (color == 2) { face[0] = floats(f + (big ? 8 : 4)); face[1] = big && !volume ? floats(f + 12) : vdupq_n_f32(0); }
            p += big ? 16 : 8;
            continue;
        }
        if (type != 7) { p += 8; continue; }
        if (list == 1 || list == 3 || !s) { p += 16; continue; }
        if (control_now >> 29 == 5) { /* a sprite: a b c d, d's depth on their plane */
            struct vertex *const q = &built->vertices[built->vertex_count];
            int i;
            float d;
            if (built->vertex_count + 4 > MOST_VERTICES) return;
            for (i = 0; i < 4; i++) {
                place(&q[i], f[1 + i * 3], f[2 + i * 3], i < 3 ? f[3 + i * 3] : 0);
                if (i < 3) { q[i].u = half(p[13 + i] >> 16); q[i].v = half(p[13 + i] & 0xffff); }
            }
            d = (q[0].x - q[1].x) * (q[2].y - q[1].y) - (q[2].x - q[1].x) * (q[0].y - q[1].y);
            if (d != 0) {
                const float k1 = ((q[3].x - q[1].x) * (q[2].y - q[1].y) - (q[2].x - q[1].x) * (q[3].y - q[1].y)) / d;
                const float k2 = ((q[0].x - q[1].x) * (q[3].y - q[1].y) - (q[3].x - q[1].x) * (q[0].y - q[1].y)) / d;
                q[3].z = q[1].z + k1 * (q[0].z - q[1].z) + k2 * (q[2].z - q[1].z);
                q[3].u = q[1].u + k1 * (q[0].u - q[1].u) + k2 * (q[2].u - q[1].u);
                q[3].v = q[1].v + k1 * (q[0].v - q[1].v) + k2 * (q[2].v - q[1].v);
                for (i = 0; i < 4; i++) shade(&q[i], s, face[0], face[1]);
                triangle(built->vertex_count, 1, 2, s, 0, NULL, 0);
                triangle(built->vertex_count, 2, 3, s, 0, NULL, 0);
                built->vertex_count += 4;
            }
            p += 16;
            continue;
        }
        {
            struct strip t = {.p = p, .s = s, .textured = (int)(control_now >> 3 & 1), .volume = volume, .color = color, .uv16 = (int)(control_now & 1), .face = {face[0], face[1]}};
            int n = 0, i, ended = 0;
            t.stride = t.textured && (color == 1 || volume) ? 16 : 8;
            while (p < end && !ended && p[0] >> 29 == 7) {
                if (built->vertex_count + (uint32_t)n >= MOST_VERTICES) return;
                place(&built->vertices[built->vertex_count + (uint32_t)n++], ((const float *)p)[1], ((const float *)p)[2], ((const float *)p)[3]);
                ended = p[0] >> 28 & 1;
                p += t.stride;
                __builtin_prefetch(p + 64); /* the Miyoo waited here for a quarter of this function's time */
            }
            if (!ended) continue; /* a strip without an end is none */
            for (i = 0; i + 2 < n; i++) triangle(built->vertex_count + (uint32_t)i, 1, 2, s, (uint32_t)i & 1, &t, i);
            built->vertex_count += (uint32_t)n;
        }
    }
}

static void to_bands(const struct tri *f)
{
    int n = f->top / BAND;
    const int last = (f->bottom - 1) / BAND;
    for (; n <= last; n++) {
        if (built->bands[n].count == built->bands[n].room) {
            const uint32_t room = built->bands[n].room ? built->bands[n].room * 2 : 2048;
            const struct tri **const more = realloc(built->bands[n].at, room * sizeof *more);
            if (!more) return;
            built->bands[n].at = more; built->bands[n].room = room;
        }
        built->bands[n].at[built->bands[n].count++] = f;
    }
}
static int farther(const void *a, const void *b)
{
    const uint32_t *const p = *(uint32_t *const *)a, *const q = *(uint32_t *const *)b;
    return *p < *q ? -1 : *p > *q ? 1 : p < q ? -1 : 1;
}
/* near to far, in steps of a quarter of the depth's power of two; things in one step keep the game's order, which is kinder to the cache */
static void near_first(int kind)
{
    static uint16_t order[MOST_TRIS];
    uint32_t at[1024] = {0}, i, sum = 0;
    const uint32_t n = built->counts[kind];
    for (i = 0; i < n; i++) at[1023 - (keys[kind][i] >> 21 & 1023)]++;
    for (i = 0; i < 1024; i++) { const uint32_t c = at[i]; at[i] = sum; sum += c; }
    for (i = 0; i < n; i++) order[at[1023 - (keys[kind][i] >> 21 & 1023)]++] = (uint16_t)i;
    for (i = 0; i < n; i++) to_bands(&built->tris[kind][order[i]]);
}
/* SA2_STRIPS=N: write down everything in picture N's lists */
static void write_lists(void)
{
    static const char *const names[5] = {"opaque", "opaque volume", "translucent", "translucent volume", "punch-through"};
    int l;
    for (l = 0; l < 5; l++) {
        const uint32_t *p = frame->list[l];
        fprintf(stderr, "LIST %s, %u bytes\n", names[l], (unsigned)((frame->end[l] - p) * 4));
        for (; p < frame->end[l]; p += 8) {
            const float *f = (const float *)p;
            if (p[0] >> 29 == 7) fprintf(stderr, "  %08x  %.6g %.6g %.6g  %.4g %.4g  %08x %08x\n", p[0], f[1], f[2], f[3], f[4], f[5], p[6], p[7]);
            else fprintf(stderr, "H %08x %08x %08x %08x  %08x %08x %08x %08x\n", p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
        }
    }
}

/* SA2_KEEP=100,200: keep what the chip would read for those pictures, for bench/bench.c */
static void keep(void)
{
    const char *at = getenv("SA2_KEEP");
    uint32_t head[16] = {0x32415350, W, H, frame->back_color, frame->fog_color, frame->fog_density, frame->palette_format, frame->texture_control, frame->alpha_test};
    char name[64];
    FILE *f;
    int i;
    while (at && *at && strtoul(at, NULL, 10) != now) { at = strchr(at, ','); if (at) at++; }
    if (!at || !*at) return;
    snprintf(name, sizeof name, "build/frames/%05u.bin", (unsigned)now);
    if (!(f = fopen(name, "wb"))) return;
    for (i = 0; i < LISTS; i++) head[9 + i] = (uint32_t)(frame->end[i] - frame->list[i]);
    fwrite(head, 4, 16, f);
    for (i = 0; i < LISTS; i++) fwrite(frame->list[i], 4, head[9 + i], f);
    fwrite(frame->fog_table, 4, 128, f);
    fwrite(frame->palette, 4, 1024, f);
    fwrite((const void *)DC_VRAM, 1, DC_VRAM_BYTES, f);
    fclose(f);
}

/* From the nearest of the see-through triangles back to the first that is not flat on the screen: those are left to draw_fine, and so are
 * drawn after all the others, as they would have been. How many of the sorted ones are not. */
#define FINE_PIXELS 2500000.0f /* and no more than some eight screens of them */
static uint32_t take_fine(const uint32_t **sorted, uint32_t count)
{
    float pixels = 0;
    uint32_t i, k, first = count;
    built->fine_count = 0;
    memset(built->fine_in, 0, sizeof built->fine_in);
    if (!shot && os_zoom(W, H) != 2) return count;
    while (first && count - first < MOST_FINE) {
        const struct tri *const t = &built->tris[BLEND][sorted[first - 1] - keys[BLEND]];
        const struct vertex *const a = &built->vertices[t->a], *const b = a + t->b, *const c = a + t->c;
        if (a->z != b->z || a->z != c->z) break;
        pixels += 2 * fabsf((b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y));
        if (pixels > FINE_PIXELS) break;
        first--;
    }
    /* a plain area gains nothing but finer edges, and a large one costs four times as much so */
    while (first < count) {
        const struct tri *const t = &built->tris[BLEND][sorted[first] - keys[BLEND]];
        const struct vertex *const a = &built->vertices[t->a], *const b = a + t->b, *const c = a + t->c;
        if (built->states[t->state].t || fabsf((b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y)) < W * H / 8) break;
        first++;
    }
    built->fine_from = first < count ? built->vertices[built->tris[BLEND][sorted[first] - keys[BLEND]].a].z : 0;
    for (i = first; i < count; i++) {
        const struct tri *const t = &built->tris[BLEND][sorted[i] - keys[BLEND]];
        const struct vertex *const a = &built->vertices[t->a];
        struct vertex *const v = built->fine[built->fine_count].v;
        struct tri *const to = &built->fine[built->fine_count].t;
        float top, bottom;
        if (built->states[t->state].test < 6) built->fine_from = -1;
        v[0] = *a; v[1] = a[t->b]; v[2] = a[t->c];
        for (k = 0; k < 3; k++) { v[k].x *= 2; v[k].y *= 2; }
        top = least(v[0].y, least(v[1].y, v[2].y)); bottom = most(v[0].y, most(v[1].y, v[2].y));
        *to = *t;
        to->a = 0; to->b = 1; to->c = 2;
        to->top = (int16_t)pixel_from(top, FINE_H); to->bottom = (int16_t)pixel_from(bottom, FINE_H);
        if (to->top >= to->bottom) continue;
        for (k = (uint32_t)to->top / (BAND * 2); k <= (uint32_t)(to->bottom - 1) / (BAND * 2); k++) built->fine_in[k] = 1;
        built->fine_count++;
    }
    return first;
}

static int under_way;
unsigned pvr_gap; /* between the last two pictures on the screen */
unsigned pvr_waited; /* us, for the picture before, by the last pvr_draw */
static int counting, smoothing;
void pvr_smooth(int how) { smoothing = how; }
static char said[24];
static uint64_t said_until;
void pvr_say(const char *what) { snprintf(said, sizeof said, "%s", what); said_until = os_us() + 2000000; }
static uint32_t uneven; /* how much each wait differs from the one before, summed */
static char note[2][12];
static uint8_t graph[GRAPH]; /* half the rate each picture came at, the newest last */
void pvr_counter(int on) { counting = on; }
/* as they reach the screen, which is what the eye gets */
void pvr_shown(void)
{
    static uint64_t last, since;
    static uint32_t count, longest;
    const uint64_t at = os_us();
    const uint32_t gap = at - last < 1000000 ? (uint32_t)(at - last) : 1000000;
    const uint32_t high = gap ? (500000 + gap / 2) / gap : GRAPH_H;
    pvr_gap = gap;
    { static uint32_t before; uneven += gap > before ? gap - before : before - gap; before = gap; }
    last = at;
    memmove(graph, graph + 1, GRAPH - 1);
    graph[GRAPH - 1] = (uint8_t)(high > GRAPH_H ? GRAPH_H : high ? high : 1);
    if (gap > longest) longest = gap;
    count++;
    if (at - since < 500000) return;
    snprintf(note[0], sizeof note[0], "%u FPS%s", (unsigned)((count * 1000000ull + (at - since) / 2) / (at - since)) % 1000, counting == 2 ? " F" : "");
    snprintf(note[1], sizeof note[1], "%u MS", (unsigned)(longest / 1000));
    since = at; count = longest = 0;
}
/* one band, while there is time to help; 0: none is left to begin */
int pvr_help(void)
{
    const int n = under_way && atomic_load(&next_band) < JOBS ? atomic_fetch_add(&next_band, 1) : JOBS;
    if (n >= JOBS) return 0;
    draw_slowly(n);
    done(1);
    return 1;
}
/* the picture under way is drawn to its end, and shown */
void pvr_finish(void)
{
    if (!under_way) return;
    draw_bands();
    pthread_mutex_lock(&lock);
    while (!ended) pthread_cond_wait(&finished, &lock);
    pthread_mutex_unlock(&lock);
    under_way = 0;
}
void pvr_counts(uint32_t *unpacked, uint32_t *bytes, uint32_t *differ) { *unpacked = decoded; *bytes = texture_bytes; *differ = uneven; decoded = uneven = 0; }

static void round_begin(void)
{
    int i;
    os_show_start(W, H);
    under_way = 1;
    smooth = smoothing;
    separate = smooth || (os_page_busy && os_page_busy());
    ended = 0;
    for (i = 0; i < BANDS; i++) atomic_store(&band_ready[i], 0);
    atomic_store(&bands_done, 0);
    atomic_store(&next_band, 0);
    pthread_mutex_lock(&lock);
    round_now++;
    pthread_cond_signal(&begin);
    pthread_mutex_unlock(&lock);
}
/* for the settings: what the lists held is still there while the game stands still */
static int any;
int pvr_again(const struct pvr_panel *p)
{
    int i;
    if (!any || !p) return any;
    pvr_finish();
    panel.rows = p->rows; panel.at = p->at;
    for (i = 0; i < p->rows; i++) { snprintf(panel.label[i], sizeof panel.label[i], "%s", p->label[i]); snprintf(panel.value[i], sizeof panel.value[i], "%s", p->value[i]); }
    memcpy(drawn->note, note, sizeof note);
    memcpy(drawn->graph, graph, sizeof graph);
    if (!counting) drawn->note[0][0] = 0;
    drawn->said[0] = 0;
    round_begin();
    return 1;
}

/* The lists are read here and now, textures too, so the game may go on writing to both. The other core begins with the drawing;
 * pvr_finish, or the next picture, ends it */
void pvr_draw(const struct pvr_frame *f)
{
    static const uint32_t **far_first;
    uint32_t i;
    int k;
    frame = f;
    now++;
    if (!far_first) {
        pthread_t t;
        mallopt(M_MMAP_THRESHOLD, 8 << 20); /* textures come and go: from the system each time, every page would be cleared anew */
        mallopt(M_TRIM_THRESHOLD, 32 << 20);
        for (k = 0; k < 2; k++) {
            struct scene *const s = &scenes[k];
            s->vertices = malloc(MOST_VERTICES * sizeof *s->vertices);
            s->states = aligned_alloc(16, MOST_STATES * sizeof *s->states);
            for (i = 0; i < 3; i++) s->tris[i] = malloc(MOST_TRIS * sizeof **s->tris);
            s->fine = malloc(MOST_FINE * sizeof *s->fine);
        }
        for (i = 0; i < 3; i++) keys[i] = malloc(MOST_TRIS * 4);
        if (getenv("SA2_SMOOTH")) smoothing = atoi(getenv("SA2_SMOOTH")); /* bench */
        if (getenv("SA2_SLOW")) slow = atoi(getenv("SA2_SLOW"));
        if (getenv("SA2_FINE_SHOTS")) shot = calloc(FINE_W * FINE_H, 4);
        far_first = malloc(MOST_TRIS * sizeof *far_first);
        for (i = 0; i < 1024; i++) { uint32_t b, r = 0; for (b = 0; b < 10; b++) r |= (i >> b & 1) << (2 * b); twist[i] = r; }
        pthread_create(&t, NULL, helper, NULL);
        pthread_detach(t);
    }
    { static int at = -1; if (at < 0) at = getenv("SA2_STRIPS") ? atoi(getenv("SA2_STRIPS")) : 0; if (at && now == (uint32_t)at) write_lists(); }
    if (getenv("SA2_KEEP")) keep();
    built->vertex_count = built->state_count = built->counts[0] = built->counts[1] = built->counts[2] = 0;
    for (i = 0; i < BANDS; i++) built->bands[i].count = 0;
    fog_bgr = packed(f->fog_color & 0xffffff);
    fog_scale = (float)(f->fog_density >> 8 & 255) / 128.0f * ldexpf(1.0f, (int8_t)(f->fog_density & 255));
    draw_list(0);
    draw_list(4);
    draw_list(2);
    near_first(SOLID);
    near_first(PUNCH);
    for (i = 0; i < built->counts[BLEND]; i++) far_first[i] = &keys[BLEND][i];
    qsort(far_first, built->counts[BLEND], sizeof *far_first, farther);
    const uint32_t coarse = take_fine(far_first, built->counts[BLEND]);
    for (i = 0; i < coarse; i++) to_bands(&built->tris[BLEND][far_first[i] - keys[BLEND]]);
    built->back_color = f->back_color;
    built->alpha_test = f->alpha_test;
    memcpy(built->note, note, sizeof note);
    memcpy(built->graph, graph, sizeof graph);
    if (!counting) built->note[0][0] = 0;
    if (said[0] && os_us() > said_until) said[0] = 0;
    memcpy(built->said, said, sizeof said);
    { const uint64_t from = os_us(); pvr_finish(); /* the one before */ pvr_waited = (unsigned)(os_us() - from); }
    bury();
    any = 1;
    { struct scene *const s = built; built = drawn; drawn = s; }
    round_begin();
}
