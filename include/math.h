/* math.h: float math for the game's sources. On the console a double is a float; so it is here (the Makefile's -Ddouble=float). */
#ifndef MATH_H
#define MATH_H
#define MATHF_H
#include <float_constants.h>
float acosf(float), asinf(float), atan2f(float, float), atanf(float), ceilf(float), floorf(float), logf(float), log2f(float), log10f(float), logbf(float);
float modff(float, float *), powf(float, float), sqrtf(float), cbrtf(float), sinf(float), cosf(float), tanf(float), expf(float), exp2f(float), fabsf(float);
float frexpf(float, int *), ldexpf(float, int), fmodf(float, float), remainderf(float, float), roundf(float), truncf(float), copysignf(float, float);
float sinhf(float), coshf(float), tanhf(float), asinhf(float), acoshf(float), atanhf(float), hypotf(float, float), fminf(float, float), fmaxf(float, float);
float fmaf(float, float, float), lgammaf(float), tgammaf(float), erff(float), erfcf(float), nextafterf(float, float), fdimf(float, float), rintf(float);
float remquof(float, float, int *), scalbnf(float, int), expm1f(float), log1pf(float), nearbyintf(float); int ilogbf(float); long lrintf(float), lroundf(float);
void sincosf(float, float *, float *);
#define frexp frexpf
#define atan2 atan2f
#define cos cosf
#define log10 log10f
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define HUGE_VALF __builtin_inff()
#define isinf(x) __builtin_isinf(x)
#define isnan(x) __builtin_isnan(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4
#define fpclassify(x) __builtin_fpclassify(FP_NAN, FP_INFINITE, FP_NORMAL, FP_SUBNORMAL, FP_ZERO, x)
#define FP_ILOGB0 (-2147483647 - 1)
#define FP_ILOGBNAN 2147483647
#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif
#endif
