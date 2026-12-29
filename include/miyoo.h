/* miyoo.h: read before every source of the game. The decompilation's non-Dreamcast C, for 32-bit ARM. */
#ifndef MIYOO_H
#define MIYOO_H
#define MIYOO 1
#ifndef __ASSEMBLER__
/* the math library the decompilation's port calls (SH4ZAM, MIT), in its plain C form */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <sh4zam/shz_scalar.h>
#include <sh4zam/shz_trig.h>
#include <sh4zam/shz_vector.h>
#include <sh4zam/shz_xmtrx.h>
/* SHC's intrinsic: undeclared, its result would come back as an integer */
static inline float miyoo_fabsf(float v) { return __builtin_fabsf(v); }
#define _builtin_fabsf(v) miyoo_fabsf(v)
#define double float /* the console's compiler makes them one type */
#endif
#endif
