/* juno_dco.c — DCO: saw + pulse (PWM) + sub-octave square + sine + noise.
 *
 * Band-limited with polyBLEP. Phase is a uint32 cycle counter so the saw
 * edge does not drift. The add is an integer add. The sine uses the same
 * fastmath the rest of the engine uses. The per-sample body is juno_dco_next
 * in juno_hot.h, inlined into the voice loop.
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
