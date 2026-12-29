/* sh4c.h: what the C that tools/sh2c.py writes calls. */
#ifndef SH4C_H
#define SH4C_H
typedef unsigned int u32; typedef int s32; typedef unsigned short u16; typedef short s16; typedef unsigned char u8; typedef signed char s8;
typedef unsigned long long u64;
union word { u32 u; float f; };
typedef u32 __attribute__((may_alias)) sh_u32; typedef u16 __attribute__((may_alias)) sh_u16; typedef float __attribute__((may_alias)) sh_f32;
#define LD32(a) (*(const sh_u32 *)(a))
#define LD16(a) ((u32)(s32)(s16)*(const sh_u16 *)(a))
#define LD8(a) ((u32)(s32)*(const s8 *)(a))
#define LDF(a) (*(const sh_f32 *)(a))
#define ST32(a, v) (*(sh_u32 *)(a) = (v))
#define ST16(a, v) (*(sh_u16 *)(a) = (u16)(v))
#define ST8(a, v) (*(u8 *)(a) = (u8)(v))
#define STF(a, v) (*(sh_f32 *)(a) = (v))
#define FBITS(v) (((union { float f; u32 u; }){ .f = (v) }).u)
#define BITSF(v) (((union { u32 u; float f; }){ .u = (v) }).f)
float *shz_xf_(void);
void sh_fsca(u32 angle, float *s, float *c);
#ifdef __cplusplus
#endif
extern struct sh_xmtrx *shz_xmtrx_state_raw(void) __asm__("shz_xmtrx_state_");
static inline float *sh_xf(void) { return (float *)shz_xmtrx_state_raw(); }
static inline float sh_fsrra(float v) { return 1.0f / __builtin_sqrtf(v); }
static inline s32 sh_ftrc(float v) { return v >= 2147483648.0f ? 0x7fffffff : v > -2147483648.0f ? (s32)v : (s32)0x80000000; }
static inline u32 sh_shld(u32 v, s32 n) { return n >= 0 ? v << (n & 31) : (n & 31) ? v >> (32 - (n & 31)) : 0; }
static inline u32 sh_shad(u32 v, s32 n) { return n >= 0 ? v << (n & 31) : (u32)((n & 31) ? (s32)v >> (32 - (n & 31)) : (s32)v >> 31); }
#endif
