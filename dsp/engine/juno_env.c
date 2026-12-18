/* juno_env.c — ADSR, port of Env in juno-dsp.js.
 *
 * Exponential segments. Coefficients are computed in float and stored as
 * juno_s. */
#include <math.h>
#include "juno.h"

void juno_env_init(JunoEnv *e, float sr) {
  e->sr = sr;
  e->stage = JUNO_ENV_IDLE;
  e->level = JUNO_SC(0.0f);
  e->remainder = 0.0f;
  e->sustain = JUNO_SC(0.5f);
  e->ca = e->cd = e->cr = JUNO_SC(1.0f);
  juno_env_set(e, 0.01f, 0.3f, 0.5f, 0.3f);
}

/* 1 - exp(-x) loses precision when the time constant is long. For the
 * device range x <= 0.05, the first omitted term is at most x^5/120. */
static float coefficient(float sr, float seconds) {
  if (seconds < 0.0005f) seconds = 0.0005f;
  float x = 1.0f / (sr * seconds);
  if (x > 0.05f) return 1.0f - fm_expf(-x);
  return x * (1.0f - x * (0.5f - x * (1.0f / 6.0f - x / 24.0f)));
}

void juno_env_set(JunoEnv *e, float a, float d, float s, float r) {
  e->sustain = juno_clampf(s, 0.0f, 1.0f);
  e->ca = coefficient(e->sr, a);
  e->cd = coefficient(e->sr, d);
  e->cr = coefficient(e->sr, r);
}

/* Compensated addition: carry sub-ULP steps across samples, including
 * across control blocks that refresh the coefficients. Never snap just
 * because one step is too small to change the rounded level. */
static inline void approach(JunoEnv *e, float target, float coef) {
  float prev = e->level;
  float step = (target - prev) * coef + e->remainder;
  e->level = prev + step;
  e->remainder = step - (e->level - prev);
}

float juno_env_tick(JunoEnv *e) {
  switch (e->stage) {
    case JUNO_ENV_ATTACK:
      approach(e, 1.0f, e->ca);
      if (e->level > 0.9995f) {
        e->level = 1.0f;
        e->remainder = 0.0f;
        e->stage = JUNO_ENV_DECAY;
      }
      break;
    case JUNO_ENV_DECAY:
      approach(e, e->sustain, e->cd);
      if (JUNO_FABS(e->level - e->sustain) < 1e-5f) {
        e->level = e->sustain;
        e->remainder = 0.0f;
      }
      break;
    case JUNO_ENV_RELEASE:
      approach(e, 0.0f, e->cr);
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
