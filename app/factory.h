#ifndef JULIE46_FACTORY_H
#define JULIE46_FACTORY_H

/*  Slots 0..4 on a blank device. A saved slot wins: these fill only a
 *  slot that has nothing stored. Times below are the knob's own curve. */
#include "juno_params.h"

#define FACTORY_PATCHES 5

static const char *factory_name(int slot) {
  static const char *const name[FACTORY_PATCHES] = {
    "bass", "warm pad", "plucked", "vince's lead", "fantasy BD"
  };
  if (slot < 0 || slot >= FACTORY_PATCHES) return 0;
  return name[slot];
}

static void factory_params(int slot, float *p) {
  int i;
  if (!p) return;
  for (i = 0; i < JUNO_NPARAMS; i++) p[i] = juno_param_default[i];
  switch (slot) {
  case 0: /* saw and sub, one note, the filter closes after the attack */
    p[JUNO_SAW] = 0.65f;
    p[JUNO_PULSE] = 0.20f;
    p[JUNO_SUB] = 0.85f;
    p[JUNO_PW] = 0.40f;
    p[JUNO_HPF] = 0.20f;
    p[JUNO_CUTOFF] = 0.30f;
    p[JUNO_RES] = 0.28f;
    p[JUNO_VCF_ENV] = 0.48f;
    p[JUNO_VCF_KEY] = 0.30f;
    p[JUNO_ATTACK] = 0.08f;
    p[JUNO_DECAY] = 0.42f;
    p[JUNO_SUSTAIN] = 0.40f;
    p[JUNO_RELEASE] = 0.32f;
    p[JUNO_POLYPHONY] = 0.0f;
    p[JUNO_UNISON] = 1.0f;
    p[JUNO_UNISON_DETUNE] = 0.18f;
    p[JUNO_VOLUME] = 0.78f;
    p[JUNO_CHORUS] = 1.0f;
    p[JUNO_REVERB] = 0.12f;
    p[JUNO_DRIVE] = 0.18f;
    break;
  case 1: /* slow attack, both choruses, a little room */
    p[JUNO_SAW] = 0.80f;
    p[JUNO_PULSE] = 0.55f;
    p[JUNO_SUB] = 0.12f;
    p[JUNO_PW] = 0.62f;
    p[JUNO_PWM] = 0.22f;
    p[JUNO_LFO_RATE] = 0.22f;
    p[JUNO_LFO_TO_VCF] = 0.10f;
    p[JUNO_HPF] = 0.50f;
    p[JUNO_CUTOFF] = 0.56f;
    p[JUNO_RES] = 0.16f;
    p[JUNO_VCF_ENV] = 0.22f;
    p[JUNO_VCF_KEY] = 0.40f;
    p[JUNO_ATTACK] = 0.74f;
    p[JUNO_DECAY] = 0.70f;
    p[JUNO_SUSTAIN] = 0.78f;
    p[JUNO_RELEASE] = 0.76f;
    p[JUNO_VOLUME] = 0.60f;
    p[JUNO_CHORUS] = 3.0f;
    p[JUNO_REVERB] = 0.40f;
    break;
  case 2: /* no sustain, the filter opens on the attack and shuts */
    p[JUNO_SAW] = 0.15f;
    p[JUNO_PULSE] = 0.90f;
    p[JUNO_SUB] = 0.12f;
    p[JUNO_PW] = 0.22f;
    p[JUNO_HPF] = 0.28f;
    p[JUNO_CUTOFF] = 0.58f;
    p[JUNO_RES] = 0.46f;
    p[JUNO_VCF_ENV] = 0.75f;
    p[JUNO_VCF_KEY] = 0.60f;
    p[JUNO_ATTACK] = 0.0f;
    p[JUNO_DECAY] = 0.46f;
    p[JUNO_SUSTAIN] = 0.0f;
    p[JUNO_RELEASE] = 0.40f;
    p[JUNO_VOLUME] = 0.75f;
    p[JUNO_CHORUS] = 1.0f;
    p[JUNO_REVERB] = 0.28f;
    break;
  case 3: /* bright, chorus II, a short glide, one note */
    p[JUNO_SAW] = 1.0f;
    p[JUNO_PULSE] = 0.45f;
    p[JUNO_PW] = 0.48f;
    p[JUNO_PWM] = 0.38f;
    p[JUNO_LFO_RATE] = 0.48f;
    p[JUNO_CUTOFF] = 0.78f;
    p[JUNO_RES] = 0.20f;
    p[JUNO_VCF_ENV] = 0.32f;
    p[JUNO_VCF_KEY] = 0.25f;
    p[JUNO_ATTACK] = 0.04f;
    p[JUNO_DECAY] = 0.38f;
    p[JUNO_SUSTAIN] = 0.72f;
    p[JUNO_RELEASE] = 0.34f;
    p[JUNO_GLIDE] = 0.30f;
    p[JUNO_POLYPHONY] = 0.0f;
    p[JUNO_UNISON] = 1.0f;
    p[JUNO_UNISON_DETUNE] = 0.14f;
    p[JUNO_VOLUME] = 0.72f;
    p[JUNO_CHORUS] = 2.0f;
    p[JUNO_DELAY] = 0.20f;
    p[JUNO_DELAY_TIME] = 0.42f;
    p[JUNO_DELAY_FB] = 0.28f;
    p[JUNO_DELAY_TONE] = 0.55f;
    p[JUNO_REVERB] = 0.22f;
    break;
  case 4: /* sine body, a pitch drop, a little noise for the click */
    p[JUNO_SUB] = 0.28f;
    p[JUNO_NOISE] = 0.38f;
    p[JUNO_SINE] = 1.0f;
    p[JUNO_CUTOFF] = 0.38f;
    p[JUNO_RES] = 0.12f;
    p[JUNO_VCF_ENV] = 0.50f;
    p[JUNO_ATTACK] = 0.0f;
    p[JUNO_DECAY] = 0.50f;
    p[JUNO_SUSTAIN] = 0.0f;
    p[JUNO_RELEASE] = 0.34f;
    p[JUNO_POLYPHONY] = 0.0f;
    p[JUNO_VOLUME] = 0.85f;
    p[JUNO_REVERB] = 0.30f;
    p[JUNO_PITCH_ENV] = 0.55f;
    p[JUNO_PITCH_ENV_DECAY] = 0.40f;
    break;
  default:
    break;
  }
}

#endif
