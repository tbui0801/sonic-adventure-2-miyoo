/* pvr.c: draws the Dreamcast graphics chip's list in software.
 *
 * The game's own drawing code writes what the chip would read: polygon headers and vertices already on the screen, with
 * z as 1/w. This file reads those lists, unpacks textures, and fills triangles into a W x H picture. It is a first version
 * made to be right; the paths that matter are to be made fast once a picture is there to compare with.
 * Not done: modifier volumes (shadows), bump maps, trilinear and bilinear filtering, the second volume's colors. */
#include "os.h"
void os_show(const uint32_t *pixels, int w, int h);
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 320
#define H 240
#define SCREEN_W 640.0f
#define SCREEN_H 480.0f
#define MOST_VERTICES 1024
#define MOST_TRANS 24000

struct vertex { float x, y, z, u, v; float b[4], o[4], fog; }; /* colors r g b a, 0 to 255 */
struct state { uint32_t control, isp, tsp, tex; int list; int clip_mode; int clip[4]; };
struct texture { uint32_t tex, size, from, bytes; uint32_t *at; uint16_t w, h; uint8_t shift_u, shift_v; uint8_t used, wrong; uint32_t last, palette_sum; };

static uint32_t picture[W * H];
static float depth[W * H];
static const struct pvr_frame *frame;
static uint32_t now;
struct pvr_count { uint32_t strips, triangles, drawn, pixels, sprites, volumes, textures; } pvr_count;

/* ---- textures ---- */
#define TEXTURES 1024
#define TEXTURE_BYTES (20u << 20)
#define LARGEST 128
static struct texture textures[TEXTURES];
static uint32_t texture_bytes;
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

static void release(struct texture *t)
{
    if (!t->at) return;
    free(t->at);
    t->at = NULL;
    texture_bytes -= (uint32_t)t->w * t->h * 4;
}

void pvr_texture_written(uint32_t offset, uint32_t bytes)
{
    int i;
    offset &= DC_VRAM_BYTES - 1;
    for (i = 0; i < TEXTURES; i++)
        if (textures[i].at && textures[i].from < offset + bytes && offset < textures[i].from + textures[i].bytes) release(&textures[i]);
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
    uint32_t base = (t->tex & 0x1fffff) << 3, lw = w, lh = h, skip = 0, x, y, line, end;
    int level = 0, i;
    const uint16_t *book = (const uint16_t *)(ram + base);
    /* no more texels than the picture can show */
    while (lw > LARGEST || lh > LARGEST) {
        if (!mip) break;
        lw >>= 1; lh >>= 1; level++;
    }
    while (lw >> skip > LARGEST || lh >> skip > LARGEST) skip++;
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
    t->w = (uint16_t)(lw >> skip);
    t->h = (uint16_t)(lh >> skip);
    for (t->shift_u = 0; 1u << t->shift_u < t->w; t->shift_u++) {}
    for (t->shift_v = 0; 1u << t->shift_v < t->h; t->shift_v++) {}
    t->at = malloc((size_t)t->w * t->h * 4);
    if (!t->at) return 0;
    texture_bytes += (uint32_t)t->w * t->h * 4;
    t->from = (t->tex & 0x1fffff) << 3;
    t->bytes = end - t->from;
    t->palette_sum = paletted ? palette_sum(t->tex, format) : 0;
    at = ram + base;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++) {
            const uint32_t sx = x << skip, sy = y << skip;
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
    pvr_count.textures++;
    return 1;
}

static struct texture *texture(uint32_t tex, uint32_t tsp)
{
    const uint32_t size = tsp & 63, format = tex >> 27 & 7;
    uint32_t slot = (tex * 2654435761u ^ size * 40503u) >> 22, i;
    struct texture *oldest = NULL;
    if (format == 4 || format == 7) return NULL;
    for (i = 0; i < 16; i++) {
        struct texture *t = &textures[(slot + i) & (TEXTURES - 1)];
        if (t->at && t->tex == tex && t->size == size) {
            if (t->last != now && (format == 5 || format == 6) && palette_sum(tex, (int)format) != t->palette_sum) { release(t); oldest = t; break; }
            t->last = now;
            return t;
        }
        if (!oldest || !t->at || (oldest->at && t->last < oldest->last)) if (!oldest || oldest->at) oldest = t;
    }
    release(oldest);
    if (texture_bytes > TEXTURE_BYTES)
        for (i = 0; i < TEXTURES; i++) if (textures[i].at && textures[i].last + 2 < now) release(&textures[i]);
    oldest->tex = tex;
    oldest->size = size;
    oldest->last = now;
    return decode(oldest) ? oldest : NULL;
}

/* ---- pixels ---- */
static inline uint32_t scale(uint32_t c, uint32_t by) { return (c * (by + (by >> 7))) >> 8; } /* 0 to 255 times 0 to 255 */
static uint32_t factor(int f, uint32_t other, uint32_t sa, uint32_t da)
{
    switch (f) {
    case 0: return 0;
    case 1: return 255;
    case 2: return other;
    case 3: return 255 - other;
    case 4: return sa;
    case 5: return 255 - sa;
    case 6: return da;
    default: return 255 - da;
    }
}

enum { SOLID, PUNCH, BLEND };
/* fill one triangle. kind, textured, shading and test are constants in each caller, so each gets its own loop */
static inline __attribute__((always_inline)) void fill(const struct vertex *a, const struct vertex *b, const struct vertex *c, const struct texture *t,
                                                       const struct state *s, const int kind)
{
    const uint32_t tsp = s->tsp;
    const int textured = t != NULL, shading = (int)(tsp >> 6 & 3), offset = textured && (s->isp >> 24 & 1), use_alpha = (int)(tsp >> 20 & 1);
    const int tex_alpha = !(tsp >> 19 & 1), test = kind == BLEND ? 6 : (int)(s->isp >> 29), write = kind != BLEND && !(s->isp >> 26 & 1);
    const int fog_mode = (int)(tsp >> 22 & 3), fogged = fog_mode == 0 || fog_mode == 1, from = (int)(tsp >> 29), to = (int)(tsp >> 26 & 7);
    const float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    const float one = 1.0f / area;
    float left, right, top, bottom;
    int x, y, x0, x1, y0, y1, i;
    float dx[13], dy[13], at[13];
#define N 13
    if (!(fabsf(area) > 1e-6f) || !isfinite(one)) return;
    top = fminf(a->y, fminf(b->y, c->y)); bottom = fmaxf(a->y, fmaxf(b->y, c->y));
    left = fminf(a->x, fminf(b->x, c->x)); right = fmaxf(a->x, fmaxf(b->x, c->x));
    y0 = top <= 0 ? 0 : top >= H ? H : (int)ceilf(top - 0.5f); y1 = bottom >= H ? H : bottom <= 0 ? 0 : (int)ceilf(bottom - 0.5f);
    if (s->clip_mode == 2) {
        if (y0 < s->clip[1]) y0 = s->clip[1];
        if (y1 > s->clip[3]) y1 = s->clip[3];
    }
    if (y0 >= y1 || right <= 0 || left >= W) return;
    pvr_count.drawn++;
    {
        /* what changes over the triangle: z, u*z, v*z, colors, fog */
        float va[N] = {a->z, a->u * a->z, a->v * a->z, a->b[0], a->b[1], a->b[2], a->b[3], a->o[0], a->o[1], a->o[2], a->fog};
        float vb[N] = {b->z, b->u * b->z, b->v * b->z, b->b[0], b->b[1], b->b[2], b->b[3], b->o[0], b->o[1], b->o[2], b->fog};
        float vc[N] = {c->z, c->u * c->z, c->v * c->z, c->b[0], c->b[1], c->b[2], c->b[3], c->o[0], c->o[1], c->o[2], c->fog};
        for (i = 0; i < 11; i++) {
            const float p = vb[i] - va[i], q = vc[i] - va[i];
            dx[i] = (p * (c->y - a->y) - q * (b->y - a->y)) * one;
            dy[i] = (q * (b->x - a->x) - p * (c->x - a->x)) * one;
            at[i] = va[i];
        }
    }
    for (y = y0; y < y1; y++) {
        const float cy = (float)y + 0.5f;
        const struct vertex *e[4] = {a, b, c, a};
        float l = 1e9f, r = -1e9f, v[N];
        uint32_t *pixel;
        float *z;
        int32_t col[8], step[8];
        for (i = 0; i < 3; i++) {
            const struct vertex *p = e[i], *q = e[i + 1];
            if ((p->y <= cy) != (q->y <= cy)) {
                const float ex = p->x + (cy - p->y) * (q->x - p->x) / (q->y - p->y);
                if (ex < l) l = ex;
                if (ex > r) r = ex;
            }
        }
        x0 = l <= 0 ? 0 : l >= W ? W : (int)ceilf(l - 0.5f); x1 = r >= W ? W : r <= 0 ? 0 : (int)ceilf(r - 0.5f);
        if (s->clip_mode == 2) {
            if (x0 < s->clip[0]) x0 = s->clip[0];
            if (x1 > s->clip[2]) x1 = s->clip[2];
        }
        if (x0 >= x1) continue;
        for (i = 0; i < 11; i++) v[i] = at[i] + dx[i] * ((float)x0 + 0.5f - a->x) + dy[i] * (cy - a->y);
        for (i = 0; i < 8; i++) { col[i] = (int32_t)(v[3 + i] * 65536.0f); step[i] = (int32_t)(dx[3 + i] * 65536.0f); }
        pixel = picture + y * W + x0;
        z = depth + y * W + x0;
        for (x = x0; x < x1; x++, pixel++, z++, v[0] += dx[0], v[1] += dx[1], v[2] += dx[2]) {
            uint32_t R, G, B, A;
            int pass;
            switch (test) {
            case 0: pass = 0; break;
            case 1: pass = v[0] < *z; break;
            case 2: pass = v[0] == *z; break;
            case 3: pass = v[0] <= *z; break;
            case 4: pass = v[0] > *z; break;
            case 5: pass = v[0] != *z; break;
            case 6: pass = v[0] >= *z; break;
            default: pass = 1; break;
            }
            if (!pass) goto next;
            R = clamp255(col[0] >> 16); G = clamp255(col[1] >> 16); B = clamp255(col[2] >> 16); A = use_alpha ? clamp255(col[3] >> 16) : 255;
            if (textured) {
                const float w = 1.0f / v[0];
                int32_t tu = (int32_t)floorf(v[1] * w * (float)t->w), tv = (int32_t)floorf(v[2] * w * (float)t->h);
                uint32_t texel, tr, tg, tb, ta;
                if (tsp >> 16 & 1) tu = tu < 0 ? 0 : tu >= t->w ? t->w - 1 : tu;
                else if (tsp >> 18 & 1 && tu & t->w) tu = ~tu;
                if (tsp >> 15 & 1) tv = tv < 0 ? 0 : tv >= t->h ? t->h - 1 : tv;
                else if (tsp >> 17 & 1 && tv & t->h) tv = ~tv;
                texel = t->at[(uint32_t)(tv & (t->h - 1)) << t->shift_u | (uint32_t)(tu & (t->w - 1))];
                tr = texel >> 16 & 255; tg = texel >> 8 & 255; tb = texel & 255; ta = tex_alpha ? texel >> 24 : 255;
                switch (shading) {
                case 0: R = tr; G = tg; B = tb; A = ta; break;
                case 1: R = scale(tr, R); G = scale(tg, G); B = scale(tb, B); A = ta; break;
                case 2: R = scale(tr, ta) + scale(R, 255 - ta); G = scale(tg, ta) + scale(G, 255 - ta); B = scale(tb, ta) + scale(B, 255 - ta); break;
                default: R = scale(tr, R); G = scale(tg, G); B = scale(tb, B); A = scale(ta, A); break;
                }
                if (offset) { R += clamp255(col[4] >> 16); G += clamp255(col[5] >> 16); B += clamp255(col[6] >> 16); if (R > 255) R = 255; if (G > 255) G = 255; if (B > 255) B = 255; }
            }
            if (kind == PUNCH && A < frame->alpha_test) goto next;
            if (fogged) {
                const uint32_t f = clamp255(col[7] >> 16), g = 255 - f;
                R = scale(R, g) + scale(frame->fog_color >> 16 & 255, f); G = scale(G, g) + scale(frame->fog_color >> 8 & 255, f); B = scale(B, g) + scale(frame->fog_color & 255, f);
            }
            if (kind == BLEND) {
                const uint32_t d = *pixel, dr = d >> 16 & 255, dg = d >> 8 & 255, db = d & 255;
                if (from == 4 && to == 5) {
                    const uint32_t i2 = 255 - A;
                    R = scale(R, A) + scale(dr, i2); G = scale(G, A) + scale(dg, i2); B = scale(B, A) + scale(db, i2);
                } else {
                    R = scale(R, factor(from, dr, A, 255)) + scale(dr, factor(to, R, A, 255));
                    G = scale(G, factor(from, dg, A, 255)) + scale(dg, factor(to, G, A, 255));
                    B = scale(B, factor(from, db, A, 255)) + scale(db, factor(to, B, A, 255));
                    if (R > 255) R = 255;
                    if (G > 255) G = 255;
                    if (B > 255) B = 255;
                }
            }
            *pixel = R << 16 | G << 8 | B;
            if (write) *z = v[0];
            pvr_count.pixels++;
        next:
            for (i = 0; i < 8; i++) col[i] += step[i];
        }
    }
}

/* ---- the lists ---- */
struct triangle { struct vertex v[3]; struct state s; const struct texture *t; float key; uint32_t order; };
static struct triangle *trans;
static uint32_t trans_count;

static int nearer(const void *a, const void *b)
{
    const struct triangle *const p = *(struct triangle *const *)a, *const q = *(struct triangle *const *)b;
    return p->key < q->key ? -1 : p->key > q->key ? 1 : p->order < q->order ? -1 : 1;
}

static float fog_of(float z)
{
    const uint32_t d = frame->fog_density;
    float w = z * (float)(d >> 8 & 255) / 128.0f * ldexpf(1.0f, (int8_t)(d & 255));
    uint32_t bits, i, pair;
    union { float f; uint32_t u; } n;
    if (!(w >= 1.0f)) w = 1.0f;
    if (w > 255.9999f) w = 255.9999f;
    n.f = w;
    bits = n.u;
    i = ((bits >> 23) - 127) * 16 + (bits >> 19 & 15);
    pair = frame->fog_table[i & 127];
    { const float part = (float)(bits & 0x7ffff) / 524288.0f; return (float)(pair >> 8 & 255) * (1 - part) + (float)(pair & 255) * part; }
}

static void triangle(const struct vertex *a, const struct vertex *b, const struct vertex *c, const struct state *s, const struct texture *t, int odd)
{
    const int cull = (int)(s->isp >> 27 & 3);
    pvr_count.triangles++;
    if (cull >= 2) {
        float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
        if (odd) area = -area;
        if (cull == 2 ? area < 0 : area > 0) return;
    }
    if (!(isfinite(a->x + a->y + a->z) && isfinite(b->x + b->y + b->z) && isfinite(c->x + c->y + c->z))) return;
    if (s->list == 2) {
        struct triangle *to;
        if (trans_count == MOST_TRANS) return;
        to = &trans[trans_count];
        to->v[0] = *a; to->v[1] = *b; to->v[2] = *c; to->s = *s; to->t = t;
        to->key = a->z + b->z + c->z;
        to->order = trans_count++;
    } else if (s->list == 4) fill(a, b, c, t, s, PUNCH);
    else fill(a, b, c, t, s, SOLID);
}

static void packed(float *to, uint32_t c) { to[0] = (float)(c >> 16 & 255); to[1] = (float)(c >> 8 & 255); to[2] = (float)(c & 255); to[3] = (float)(c >> 24); }
static float half(uint32_t h) { union { uint32_t u; float f; } n; n.u = h << 16; return n.f; }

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

static void draw_list(int list)
{
    static struct vertex v[MOST_VERTICES];
    const uint32_t *p = frame->list[list], *const end = frame->end[list];
    struct state s = {.list = list};
    const struct texture *t = NULL;
    float face[2][4] = {{255, 255, 255, 255}, {0}};
    int n = 0, color = 0, volume = 0;
    while (p < end) {
        const uint32_t control = p[0], type = control >> 29;
        const float *f = (const float *)p;
        if (type == 0) { p += 8; n = 0; continue; }
        if (type == 1) {
            s.clip[0] = (int)(p[4] * 16); s.clip[1] = (int)(p[5] * 16); s.clip[2] = (int)(p[6] + 1) * 16; s.clip[3] = (int)(p[7] + 1) * 16;
            p += 8;
            continue;
        }
        if (type == 4 || type == 5) {
            const int big = type == 4 && (control >> 4 & 3) == 2 && ((control >> 2 & 3) == 3 || (control >> 6 & 3) == 3);
            n = 0;
            s.control = control; s.isp = p[1]; s.tsp = p[2]; s.tex = p[3];
            s.clip_mode = (int)(control >> 16 & 3);
            /* the chip takes these from the control word */
            s.isp = (s.isp & ~0x03c00000u) | (control & 15) << 22;
            color = (int)(control >> 4 & 3);
            volume = (control >> 6 & 3) == 3;
            if (list == 1 || list == 3) { p += 8; continue; }
            if (type == 5) { packed(face[0], p[4]); packed(face[1], p[5]); }
            else if (color == 2) {
                const float *c = f + (big ? 8 : 4);
                int i;
                for (i = 0; i < 4; i++) { face[0][i] = c[(i + 1) & 3] * 255.0f; face[1][i] = big && !volume ? c[4 + ((i + 1) & 3)] * 255.0f : 0; }
            }
            t = control & 8 ? texture(s.tex, s.tsp) : NULL;
            if (control & 8 && !t) s.isp &= ~(1u << 25);
            p += big ? 16 : 8;
            continue;
        }
        if (type != 7) { p += 8; continue; }
        if (list == 1 || list == 3) { pvr_count.volumes++; p += 16; continue; }
        if (s.control >> 29 == 5) { /* a sprite: a b c d, d's depth on their plane */
            struct vertex q[4];
            int i;
            float d, k1, k2;
            pvr_count.sprites++;
            memset(q, 0, sizeof q);
            for (i = 0; i < 4; i++) {
                q[i].x = f[1 + i * 3] * (W / SCREEN_W); q[i].y = f[2 + i * 3] * (H / SCREEN_H);
                if (i < 3) q[i].z = f[3 + i * 3];
                memcpy(q[i].b, face[0], 16); memcpy(q[i].o, face[1], 16);
                if (i < 3) { q[i].u = half(p[13 + i] >> 16); q[i].v = half(p[13 + i] & 0xffff); }
            }
            d = (q[0].x - q[1].x) * (q[2].y - q[1].y) - (q[2].x - q[1].x) * (q[0].y - q[1].y);
            if (d != 0) {
                k1 = ((q[3].x - q[1].x) * (q[2].y - q[1].y) - (q[2].x - q[1].x) * (q[3].y - q[1].y)) / d;
                k2 = ((q[0].x - q[1].x) * (q[3].y - q[1].y) - (q[3].x - q[1].x) * (q[0].y - q[1].y)) / d;
                q[3].z = q[1].z + k1 * (q[0].z - q[1].z) + k2 * (q[2].z - q[1].z);
                q[3].u = q[1].u + k1 * (q[0].u - q[1].u) + k2 * (q[2].u - q[1].u);
                q[3].v = q[1].v + k1 * (q[0].v - q[1].v) + k2 * (q[2].v - q[1].v);
                if ((s.tsp >> 22 & 3) == 0) for (i = 0; i < 4; i++) q[i].fog = fog_of(q[i].z);
                triangle(&q[0], &q[1], &q[2], &s, t, 0);
                triangle(&q[0], &q[2], &q[3], &s, t, 0);
            }
            p += 16;
            continue;
        }
        {
            struct vertex *to = &v[n];
            const int textured = (int)(s.control >> 3 & 1), uv16 = (int)(s.control & 1), big = textured && (color == 1 || volume);
            int i;
            to->x = f[1] * (W / SCREEN_W); to->y = f[2] * (H / SCREEN_H); to->z = f[3];
            to->u = to->v = 0;
            to->o[0] = to->o[1] = to->o[2] = to->o[3] = 0;
            if (textured) {
                if (uv16) { to->u = half(p[4] >> 16); to->v = half(p[4] & 0xffff); } else { to->u = f[4]; to->v = f[5]; }
            }
            if (color == 0) {
                packed(to->b, p[!textured && volume ? 4 : 6]);
                if (textured) packed(to->o, p[7]);
            } else if (color == 1) {
                const float *c = f + (textured ? 8 : 4);
                for (i = 0; i < 4; i++) { to->b[i] = c[(i + 1) & 3] * 255.0f; if (textured) to->o[i] = c[4 + ((i + 1) & 3)] * 255.0f; }
            } else {
                const float base = f[!textured && volume ? 4 : 6];
                for (i = 0; i < 3; i++) { to->b[i] = face[0][i] * base; if (textured) to->o[i] = face[1][i] * f[7]; }
                to->b[3] = face[0][3];
            }
            for (i = 0; i < 4; i++) { to->b[i] = to->b[i] > 255 ? 255 : to->b[i] > 0 ? to->b[i] : 0; to->o[i] = to->o[i] > 255 ? 255 : to->o[i] > 0 ? to->o[i] : 0; }
            to->fog = (s.tsp >> 22 & 3) == 0 ? fog_of(to->z) : (s.tsp >> 22 & 3) == 1 ? to->o[3] : 0;
            n++;
            if (control >> 28 & 1) {
                if (!(s.isp >> 23 & 1)) for (i = 0; i + 2 < n; i++) { memcpy(v[i].b, v[i + 2].b, 16); memcpy(v[i].o, v[i + 2].o, 16); }
                for (i = 0; i + 2 < n; i++) {
                    struct vertex a = v[i], b = v[i + 1];
                    if (!(s.isp >> 23 & 1)) { memcpy(b.b, a.b, 16); memcpy(b.o, a.o, 16); }
                    if (!(s.isp >> 23 & 1)) { struct vertex c = v[i + 2]; memcpy(c.b, a.b, 16); memcpy(c.o, a.o, 16); triangle(&a, &b, &c, &s, t, i & 1); }
                    else triangle(&a, &b, &v[i + 2], &s, t, i & 1);
                }
                pvr_count.strips++;
                n = 0;
            } else if (n == MOST_VERTICES) n = 0;
            p += big ? 16 : 8;
        }
    }
}

void pvr_draw(const struct pvr_frame *f)
{
    static struct triangle **order;
    uint32_t i;
    frame = f;
    now++;
    if (!trans) {
        trans = malloc(MOST_TRANS * sizeof *trans);
        order = malloc(MOST_TRANS * sizeof *order);
        for (i = 0; i < 1024; i++) { uint32_t b, r = 0; for (b = 0; b < 10; b++) r |= (i >> b & 1) << (2 * b); twist[i] = r; }
    }
    { static int at = -1; if (at < 0) at = getenv("SA2_STRIPS") ? atoi(getenv("SA2_STRIPS")) : 0; if (at && now == (uint32_t)at) write_lists(); }
    memset(&pvr_count, 0, sizeof pvr_count);
    for (i = 0; i < W * H; i++) { picture[i] = f->back_color & 0xffffff; depth[i] = 0; }
    trans_count = 0;
    draw_list(0);
    draw_list(1);
    draw_list(4);
    draw_list(2);
    draw_list(3);
    for (i = 0; i < trans_count; i++) order[i] = &trans[i];
    qsort(order, trans_count, sizeof *order, nearer);
    for (i = 0; i < trans_count; i++) fill(&order[i]->v[0], &order[i]->v[1], &order[i]->v[2], order[i]->t, &order[i]->s, BLEND);
    os_show(picture, W, H);
}
