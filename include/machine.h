/* machine.h: the Dreamcast compiler's special functions, in plain C. */
#ifndef MACHINE_H
#define MACHINE_H
#include <zam.h>
#include <string.h>
#define IMASK_ALL 15
#define FPSCR_DN 0x40000
#define FPSCR_PR 0x80000
void set_imask(int mask);
int get_imask(void);
static inline void *get_vbr(void) { return 0; }
static inline void set_fpscr(int v) { (void)v; }
static inline int get_fpscr(void) { return FPSCR_DN; }
static inline void fsca(long angle, float *s, float *c) { shz_sincos_t p = shz_sincosu16((uint16_t)angle); *s = p.sin; *c = p.cos; }
static inline float fsrra(float x) { return 1.0f / __builtin_sqrtf(x); }
#define ld_ext(m) shz_xmtrx_load_unaligned_4x4((const float *)(m))
#define st_ext(m) shz_xmtrx_store_unaligned_4x4((float *)(m))
static inline void ftrv(float *a, float *b) { shz_vec4_t v = shz_xmtrx_transform_vec4(shz_vec4_deref(a)); b[0] = v.x; b[1] = v.y; b[2] = v.z; b[3] = v.w; }
static inline int tas(char *p) { const int was = *p == 0; *p = (char)(*p | 0x80); return was; }
#define prefetch(p) ((void)(p))
#define trapa(v) __builtin_trap()
#define _builtin_strcpy strcpy
#define _builtin_strcmp strcmp
#endif
