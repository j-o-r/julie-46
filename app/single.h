/* Included first in every DSP unit of the FM-1 build.
 *
 * The engine itself is float and calls fastmath.h. This header remains
 * so a leftover double word or a libm name in the device compile becomes
 * a float and a fastmath call, instead of a soft-double the link rejects.
 */
#ifndef JULIE46_SINGLE_H
#define JULIE46_SINGLE_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "fastmath.h"

static inline float julie_ceilf(float x)
{
    float f = fm_floorf(x);
    return f == x ? f : f + 1.0f;
}

static inline float julie_log10f(float x)
{
    return fm_log2f(x) * 0.30102999566f;
}

static inline float julie_fmodf(float x, float y)
{
    return x - fm_floorf(x / y) * y;
}

static inline long julie_lroundf(float x)
{
    return (long)fm_floorf(x + 0.5f);
}

static inline int julie_isfinitef(float x)
{
    union { float f; unsigned u; } b;
    b.f = x;
    return (b.u & 0x7f800000u) != 0x7f800000u;
}

#define expf fm_expf
#define powf fm_powf
#define sinf fm_sinf
#define cosf fm_cosf
#define floorf fm_floorf
#define fabsf fm_fabsf
#define ceilf julie_ceilf
#define log10f julie_log10f
#define fmodf julie_fmodf
#define lroundf julie_lroundf
#define exp expf
#define pow powf
#define sin sinf
#define cos cosf
#define floor floorf
#define fabs fabsf
#define ceil ceilf
#define log10 log10f
#define fmod fmodf
#define lround lroundf
#define __builtin_pow powf
#ifndef PLAT_HOST
#define isfinite julie_isfinitef
#endif
#define double float

#endif
