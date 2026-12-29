/* math.c: functions the decompilation has only in the console's assembly, in C from what they compute. */
#include <ninja.h>
#include <nj_global.h>
#include "shared/vertex_colors.h"
#include "system/cache.h"
#include "system/matrix.h"
#include "system/vector.h"

void sh_fsca(unsigned angle, float *s, float *c) { const shz_sincos_t p = shz_sincosu16((uint16_t)angle); *s = p.sin; *c = p.cos; }
void zam_xmtrx_transform_points(const float *in, uint32_t in_stride, float *out, uint32_t out_stride, uint32_t count)
{
    /* each point is three floats; the strides count from one point's start to the next */
    const float (*m)[4] = (const float (*)[4])shz_xmtrx_state_();
    for (; count; count--, in = (const float *)((const char *)in + in_stride), out = (float *)((char *)out + out_stride)) {
        const float x = in[0], y = in[1], z = in[2];
        out[0] = x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0];
        out[1] = x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1];
        out[2] = x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2];
    }
}
Bool matrix_load_parent(void) { njSetMatrix(NULL, (NJS_MATRIX *)_nj_current_matrix_ptr_ - 1); return TRUE; }
Bool matrix_push_unit(void)
{
    if (!njPushMatrixEx()) return FALSE;
    njUnitMatrix(NULL);
    return TRUE;
}
void vector_sum(const NJS_VECTOR *a, const NJS_VECTOR *b, NJS_VECTOR *out) { const NJS_VECTOR r = {a->x + b->x, a->y + b->y, a->z + b->z}; *out = r; }
void vector_diff(const NJS_VECTOR *a, const NJS_VECTOR *b, NJS_VECTOR *out) { const NJS_VECTOR r = {a->x - b->x, a->y - b->y, a->z - b->z}; *out = r; }
Float vector_dot_from(const NJS_POINT3 *o, const NJS_POINT3 *a, const NJS_POINT3 *b)
{
    return (a->x - o->x) * (b->x - o->x) + (a->y - o->y) * (b->y - o->y) + (a->z - o->z) * (b->z - o->z);
}
Float vector_distance(const NJS_POINT3 *a, const NJS_POINT3 *b)
{
    const Float x = a->x - b->x, y = a->y - b->y, z = a->z - b->z;
    return __builtin_sqrtf(x * x + y * y + z * z);
}
void point_midpoint(NJS_POINT3 *a, NJS_POINT3 *b, NJS_POINT3 *mid) { const NJS_POINT3 r = {(a->x + b->x) * 0.5F, (a->y + b->y) * 0.5F, (a->z + b->z) * 0.5F}; *mid = r; }

static Uint32 shaded(Uint32 c, Uint32 by)
{
    return ((c & 255) * (by & 255)) >> 8 | ((c >> 8 & 255) * (by >> 8 & 255) & 0xff00) | ((c >> 16 & 255) * (by >> 16 & 255) & 0xff00) << 8 |
           ((c >> 24) * (by >> 24) & 0xff00) << 16;
}
Sint32 vlist_shade(Sint32 *vlist, Uint32 color)
{
    Uint32 n = (Uint32)vlist[1] >> 16;
    for (vlist += 2; n; n--, vlist += 4) vlist[3] = (Sint32)shaded((Uint32)vlist[3], color);
    return 0;
}
Sint32 vlist_copy_shaded(Sint32 *to, Sint32 *from, Uint32 color, Uint32 mask)
{
    Uint32 n = (Uint32)from[1] >> 16;
    to[0] = from[0]; to[1] = from[1];
    for (to += 2, from += 2; n; n--, to += 4, from += 4) {
        to[0] = from[0]; to[1] = from[1]; to[2] = from[2];
        to[3] = (Sint32)shaded((Uint32)from[3], color);
    }
    to[0] = from[0];
    return 0;
}
