/* juno_dco.c — DCO: saw + pulse (PWM) + sub-octave square + sine + noise.
 *
 * Band-limited with polyBLEP. Phase is a uint32 cycle counter so the saw
 * edge does not drift. The add is an integer add. The sine uses the same
 * fastmath the rest of the engine uses.
 */
#include "juno.h"

void juno_dco_spread(JunoDco *d, int voiceIndex) {
  float p = juno_fmodf((float)voiceIndex * 0.137f, 1.0f);
  float s = juno_fmodf((float)voiceIndex * 0.311f, 1.0f);
  if (p < 0.0f) p += 1.0f;
  if (s < 0.0f) s += 1.0f;
  d->phase    = (juno_cyc)(p * 4294967296.0f);
  d->subPhase = (juno_cyc)(s * 4294967296.0f);
}

void juno_dco_init(JunoDco *d, int voiceIndex) {
  /* deterministic phase spread, so six held notes do not phase-lock */
  juno_dco_spread(d, voiceIndex);
  juno_rng_init(&d->rng, (int32_t)(0x9e3779b9 + voiceIndex * 7919));
  d->sawLvl = 1.0f; d->pulseLvl = 0.0f; d->subLvl = 0.0f;
  d->sineLvl = 0.0f; d->noiseLvl = 0.0f;
  d->pwBase = 0.5f;
}

float juno_dco_next(JunoDco *d, float dt, float lfo, float pwmDepth) {
  float ph, sp;
  /* 2^32 counts per cycle. The scale is a power of two, so the multiply
   * stays in float and the add is an integer add. */
  d->phase += (juno_cyc)(dt * 4294967296.0f + 0.5f);
  ph = (float)d->phase * (1.0f / 4294967296.0f);
  /* --- saw --- */
  float saw = 2.0f * ph - 1.0f - juno_polyblep(ph, dt);

  /* --- pulse, width modulated --- */
  float pw = juno_clampf(d->pwBase + pwmDepth * lfo * 0.45f, 0.03f, 0.97f);
  float pulse = ph < pw ? 1.0f : -1.0f;
  pulse += juno_polyblep(ph, dt);
  float ph2 = ph - pw;
  if (ph2 < 0.0f) ph2 += 1.0f;
  pulse -= juno_polyblep(ph2, dt);

  /* --- sub: one octave down, square --- */
  d->subPhase += (juno_cyc)(dt * 2147483648.0f + 0.5f);
  sp = (float)d->subPhase * (1.0f / 4294967296.0f);
  float subDt = dt * 0.5f;
  float sub = sp < 0.5f ? 1.0f : -1.0f;
  sub += juno_polyblep(sp, subDt);
  float sp2 = sp - 0.5f;
  if (sp2 < 0.0f) sp2 += 1.0f;
  sub -= juno_polyblep(sp2, subDt);

  /*  The sine is the same phase as the saw. It has no harmonics, so it does
   *  not need polyBLEP, and a level of 0 must not touch the sum. */
  {
    float out = d->sawLvl * saw + d->pulseLvl * pulse + d->subLvl * sub
              + d->noiseLvl * juno_rng_next(&d->rng);
    if (d->sineLvl != 0.0f)
      out += d->sineLvl * fm_sinf(ph * 6.28318530717958647692f);
    return out;
  }
}
