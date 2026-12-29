/* juno_hot.h — per-sample voice helpers, inlined into the caller.
 *
 * The device voice loop runs from RAM. A call from that loop to another
 * translation unit is a call the compiler cannot inline, and eight voices
 * at 44.1 kHz make those calls thousands of times a block. The bodies live
 * here so the RAM loop can take them in. Host and device compute the same
 * samples: silent oscillators still advance phase and the noise RNG, and
 * 2^x is fm_exp2f, which is bit-identical to fm_powf(2, x).
 */
#ifndef JUNO_HOT_H
#define JUNO_HOT_H

#ifdef JULIE46_DEVICE
#define JUNO_HOT_INLINE __attribute__((always_inline)) static inline
/* Copied from fastmath.h: the RAM loop cannot call the flash copy of fm_sinf. */
JUNO_HOT_INLINE float juno_dco_floorf(float x)
{
  int32_t i = (int32_t)x;
  float f = (float)i;
  return f > x ? f - 1.0f : f;
}
JUNO_HOT_INLINE float juno_dco_sin_pi(float x)
{
  float x2 = x * x, p;
  p = 1.345176048e-10f;
  p = p * x2 - 2.467706523e-08f;
  p = p * x2 + 2.752946668e-06f;
  p = p * x2 - 1.984015614e-04f;
  p = p * x2 + 8.333310417e-03f;
  p = p * x2 - 1.666666459e-01f;
  p = p * x2 + 9.999999946e-01f;
  return p * x;
}
JUNO_HOT_INLINE float juno_dco_sinf(float x)
{
  float k = juno_dco_floorf(x * (1.0f / 6.28318530717959f) + 0.5f);
  float r = ((x - k * 6.28125f) - k * 1.9353071693331003e-3f) - k * 1.0253131561401567e-11f;
  return juno_dco_sin_pi(r);
}
JUNO_HOT_INLINE float juno_dco_exp2_nf(int32_t n, float f)
{
  union { float f; int32_t i; } b;
  float p;
  if (n < -126)
    return 0.0f;
  p = 1.534580891e-04f;
  p = p * f + 1.339993158e-03f;
  p = p * f + 9.618488972e-03f;
  p = p * f + 5.550328776e-02f;
  p = p * f + 2.402264689e-01f;
  p = p * f + 6.931472057e-01f;
  p = p * f + 1.0f;
  b.f = p;
  b.i += n << 23;
  return b.f;
}
JUNO_HOT_INLINE float juno_dco_exp2f(float x)
{
  float fl;
  if (x < -126.0f)
    return 0.0f;
  if (x > 127.0f)
    x = 127.0f;
  fl = juno_dco_floorf(x + 0.5f);
  return juno_dco_exp2_nf((int32_t)fl, x - fl);
}
JUNO_HOT_INLINE float juno_dco_expf(float x)
{
  float n;
  if (x < -87.3f)
    return 0.0f;
  if (x > 88.7f)
    x = 88.7f;
  n = juno_dco_floorf(x * 1.44269504088896f + 0.5f);
  x = (x - n * 0.693145752f) - n * 1.42860677e-6f;
  return juno_dco_exp2_nf((int32_t)n, x * 1.44269504088896f);
}
JUNO_HOT_INLINE float juno_dco_log2f(float x)
{
  union { float f; uint32_t u; int32_t i; } b;
  float m, t, t2, p;
  int32_t e;
  b.f = x;
  if (b.i <= 0)
    return -127.0f;
  e = ((b.i >> 23) & 0xFF) - 127;
  b.i = (b.i & 0x007FFFFF) | 0x3F800000;
  m = b.f;
  if (m > 1.41421356f) {
    m *= 0.5f;
    e += 1;
  }
  t = (m - 1.0f) / (m + 1.0f);
  t2 = t * t;
  p = 3.428278367e-01f;
  p = p * t2 + 4.115337810e-01f;
  p = p * t2 + 5.770866525e-01f;
  p = p * t2 + 9.617966483e-01f;
  p = p * t2 + 2.885390082e+00f;
  return (float)e + p * t;
}
JUNO_HOT_INLINE float juno_dco_powf(float x, float y)
{
  if (x <= 0.0f)
    return 0.0f;
  return juno_dco_exp2f(y * juno_dco_log2f(x));
}
#else
#define JUNO_HOT_INLINE static inline
#define juno_dco_sinf fm_sinf
#define juno_dco_exp2f fm_exp2f
#define juno_dco_expf fm_expf
#define juno_dco_powf fm_powf
#endif

JUNO_HOT_INLINE float juno_hot_expmap(float x, float lo, float hi)
{
  x = juno_clampf(x, 0.0f, 1.0f);
  return lo * juno_dco_powf(hi / lo, x);
}

JUNO_HOT_INLINE float juno_hot_env_coefficient(float sr, float seconds)
{
  float x;
  if (seconds < 0.0005f) seconds = 0.0005f;
  x = 1.0f / (sr * seconds);
  if (x > 0.05f) return 1.0f - juno_dco_expf(-x);
  return x * (1.0f - x * (0.5f - x * (1.0f / 6.0f - x / 24.0f)));
}

JUNO_HOT_INLINE void juno_hot_env_set(JunoEnv *e, float a, float d, float s, float r)
{
  e->sustain = juno_clampf(s, 0.0f, 1.0f);
  e->ca = juno_hot_env_coefficient(e->sr, a);
  e->cd = juno_hot_env_coefficient(e->sr, d);
  e->cr = juno_hot_env_coefficient(e->sr, r);
}

/* Compensated addition: carry sub-ULP steps across samples, including
 * across control blocks that refresh the coefficients. Never snap just
 * because one step is too small to change the rounded level. */
JUNO_HOT_INLINE void juno_env_approach(JunoEnv *e, float target, float coef)
{
  float prev = e->level;
  float step = (target - prev) * coef + e->remainder;
  e->level = prev + step;
  e->remainder = step - (e->level - prev);
}

JUNO_HOT_INLINE float juno_env_tick(JunoEnv *e)
{
  switch (e->stage) {
    case JUNO_ENV_ATTACK:
      juno_env_approach(e, 1.0f, e->ca);
      if (e->level > 0.9995f) {
        e->level = 1.0f;
        e->remainder = 0.0f;
        e->stage = JUNO_ENV_DECAY;
      }
      break;
    case JUNO_ENV_DECAY:
      /* Held notes spend most of their time already snapped to sustain.
       * Skipping the approach then is bit-identical and saves the work
       * on every sounding voice. */
      if (e->level == e->sustain && e->remainder == 0.0f)
        break;
      juno_env_approach(e, e->sustain, e->cd);
      {
        float d = (float)e->level - (float)e->sustain;
        if (d < 0.0f) d = -d;
        if (d < 1e-5f) {
          e->level = e->sustain;
          e->remainder = 0.0f;
        }
      }
      break;
    case JUNO_ENV_RELEASE:
      juno_env_approach(e, 0.0f, e->cr);
      if (e->level < 0.0002f) {
        e->level = 0.0f;
        e->remainder = 0.0f;
        e->stage = JUNO_ENV_IDLE;
      }
      break;
    default:
      break;
  }
  return e->level;
}

/* One sample. `dt` is phase-per-sample, `lfo` modulates pulse width.
 * A level of 0 skips that oscillator's polyBLEP, but phase, sub phase and
 * the noise RNG still advance so a later level change stays in step. */
JUNO_HOT_INLINE float juno_dco_next(JunoDco *d, float dt, float lfo, float pwmDepth)
{
  float ph, out = 0.0f;
  d->phase += (juno_cyc)(dt * 4294967296.0f + 0.5f);
  ph = (float)d->phase * (1.0f / 4294967296.0f);

  if (d->sawLvl != 0.0f) {
    float saw = 2.0f * ph - 1.0f - juno_polyblep(ph, dt);
    out += d->sawLvl * saw;
  }

  if (d->pulseLvl != 0.0f) {
    float pw = juno_clampf(d->pwBase + pwmDepth * lfo * 0.45f, 0.03f, 0.97f);
    float pulse = ph < pw ? 1.0f : -1.0f;
    float ph2;
    pulse += juno_polyblep(ph, dt);
    ph2 = ph - pw;
    if (ph2 < 0.0f) ph2 += 1.0f;
    pulse -= juno_polyblep(ph2, dt);
    out += d->pulseLvl * pulse;
  }

  d->subPhase += (juno_cyc)(dt * 2147483648.0f + 0.5f);
  if (d->subLvl != 0.0f) {
    float sp = (float)d->subPhase * (1.0f / 4294967296.0f);
    float subDt = dt * 0.5f;
    float sub = sp < 0.5f ? 1.0f : -1.0f;
    float sp2;
    sub += juno_polyblep(sp, subDt);
    sp2 = sp - 0.5f;
    if (sp2 < 0.0f) sp2 += 1.0f;
    sub -= juno_polyblep(sp2, subDt);
    out += d->subLvl * sub;
  }

  out += d->noiseLvl * juno_rng_next(&d->rng);
  if (d->sineLvl != 0.0f)
    out += d->sineLvl * juno_dco_sinf(ph * 6.28318530717958647692f);
  return out;
}

/* Semitones -> one DCO sample. 2^((semi-69)/12) is exp2, not pow. */
JUNO_HOT_INLINE float juno_dco_source_sample(JunoDcoSource *s, const JunoSourceCtl *ctl)
{
  juno_s hz = JUNO_SC(440.0f) * juno_dco_exp2f(
              ((juno_s)ctl->semi - JUNO_SC(69.0f)) / JUNO_SC(12.0f));
  float dt = juno_clampf((float)(hz / (juno_s)s->sr), 1e-7f, 0.49f);
  return juno_dco_next(&s->dco, dt, ctl->lfo, ctl->pwmDepth);
}

#endif /* JUNO_HOT_H */
