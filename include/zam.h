/* zam.h: what the decompilation's own zam.h gives its Dreamcast build, over SH4ZAM's plain C. */
#ifndef ZAM_H
#define ZAM_H
#include <stdint.h>
#include <sg_xpt.h>
#include <sh4zam/shz_cdefs.h>
#include <sh4zam/shz_scalar.h>
#include <sh4zam/shz_trig.h>
#include <sh4zam/shz_vector.h>
#include <sh4zam/shz_matrix.h>
#include <sh4zam/shz_xmtrx.h>
#define ZAM_INLINE static inline __attribute__((always_inline))
#define ZAM_INLINE_FLAT static inline __attribute__((always_inline, flatten))
#define ZAM_ASSERT_COMPATIBLE(name) _Static_assert(1, "")
#define shz_sincosu16_sh4 shz_sincosu16
static inline float shz_inv_sqrtf_fsrra_sh4(float x) { return 1.0f / __builtin_sqrtf(x); }
ZAM_INLINE int zam_in_system_ram(uintptr_t a) { (void)a; return 1; }
#endif
