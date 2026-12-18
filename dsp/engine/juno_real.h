/* juno_real.h — the only numeric width of the engine.
 *
 * The device FPU is single precision and has no libm. This is that width
 * on the host as well: sample state, coefficients, glide and pitch are
 * float, and the calls are the board fastmath inlined from fastmath.h.
 * Host and device compile this header with -ffp-contract=off (the device
 * has no fused multiply-add), so both compute the same values.
 */
#ifndef JUNO_REAL_H
#define JUNO_REAL_H

#include "fastmath.h"

typedef float juno_s;

#define JUNO_SIN  fm_sinf
#define JUNO_COS  fm_cosf
#define JUNO_POW  fm_powf
#define JUNO_EXP  fm_expf
#define JUNO_FMOD juno_fmodf
#define JUNO_FABS fm_fabsf
#define JUNO_SC(x) ((juno_s)(x))

static inline float juno_ceilf(float x)
{
  float f = fm_floorf(x);
  return f == x ? f : f + 1.0f;
}

static inline float juno_log10f(float x)
{
  return fm_log2f(x) * 0.30102999566f;
}

static inline float juno_fmodf(float x, float y)
{
  return x - fm_floorf(x / y) * y;
}

static inline long juno_lroundf(float x)
{
  return (long)fm_floorf(x + 0.5f);
}

#endif
