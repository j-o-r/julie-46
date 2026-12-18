/* juno_params.h — parameter table, mirroring juno106/src/juno-dsp.js.
 *
 * ORDER IS A CONTRACT. The index of each parameter is what MPC binds automation,
 * Q-Links and saved projects to. Append new parameters at the end; never insert
 * or reorder. GENERATED from examples/browser/params.json by
 * tools/gen_params.py -- edit that file, not this one.
 *
 * Values are normalised 0..1 unless the parameter is an enum, in which case the
 * value is the option index.
 */
#ifndef JUNO_PARAMS_H
#define JUNO_PARAMS_H

enum {
  JUNO_LFO_RATE = 0,
  JUNO_LFO_DELAY,
  JUNO_LFO_TO_PITCH,
  JUNO_LFO_TO_VCF,

  JUNO_MW_PITCH,
  JUNO_MW_VCF,
  JUNO_MW_PWM,
  JUNO_MW_VCA,
  JUNO_SAW,
  JUNO_PULSE,
  JUNO_SUB,
  JUNO_NOISE,
  JUNO_PW,
  JUNO_PWM,

  JUNO_HPF,
  JUNO_CUTOFF,
  JUNO_RES,
  JUNO_VCF_ENV,
  JUNO_VCF_KEY,
  JUNO_ATTACK,
  JUNO_DECAY,
  JUNO_SUSTAIN,
  JUNO_RELEASE,

  JUNO_GLIDE,

  /*  POLYPHONY replaces SOLO_VOICE at THIS INDEX. Not a reorder: the slot keeps
 *  its position, the meaning changes. That is legal precisely because nothing
 *  else moves -- a project saved with soloVoice at 24 loads with a polyphony
 *  value there, and polyphony 0 (-> 1 note) is what soloVoice meant.
 *
 *  soloVoice's six labels were six names for one behaviour: `value - 1` was an
 *  index into six identical voices, so "Solo Voice 3" and "Solo Voice 6" were
 *  the same sound. Worse, it DISABLED unison (`useUnison` required soloVoice
 *  < 0), so setting it made the Unison control do nothing -- which is the bug
 *  reported as "I cannot hear max 2 voices, it is either 1 or all 6".
 *
 *  Continuous, not an enum, so a knob and a CC reach every count:
 *      notes = 1 + round(value * 5)        clamped to 1..JUNO_MAX_NOTES
 *  The knob still travels the old 1..6 range. 5 and 6 are played as 4.    */
  JUNO_POLYPHONY,   /* default 1.0, played as JUNO_MAX_NOTES (4)            */
  JUNO_UNISON,
  JUNO_UNISON_DETUNE,
  JUNO_VEL_AMOUNT,
  JUNO_VOLUME,
  JUNO_CHORUS,
  JUNO_DELAY,
  JUNO_DELAY_TIME,
  JUNO_DELAY_FB,
  JUNO_DELAY_TONE,

  /* Unused positions keep the following controls and flash fields at
   * their existing offsets. They have no names or audio behaviour. */
  JUNO_RESERVED_34,
  JUNO_RESERVED_35,

  JUNO_REVERB,       /* per-patch send to the shared room (CC 92) */
  JUNO_RESERVED_37,  /* former patch decay, now a master setting */

  /* Appended. 0 = the voice as it always was; see juno_voice.c. */
  JUNO_DRIVE,

  /*  velToEnv scales how far the ENVELOPE travels, which is not the same thing as
 *  velAmount (velocity to VCA): that one scales the LEVEL. With velToEnv at 0 the
 *  envelope is untouched; at 1 the sustain ceiling is multiplied by the note's
 *  velocity, so a soft note opens the filter less through VCF_ENV and a hard one
 *  fully. Default 0 keeps every existing patch bit-identical -- see the law in
 *  juno_voice_render().                                                  */
  JUNO_VEL_TO_ENV,

  /*  Velocity -> CUTOFF. Zero at FULL velocity, negative below it: a hard note
 *  plays the Cutoff knob's own setting exactly, and the parameter only deepens
 *  the filter on softer notes, up to five octaves at the bottom of the velocity
 *  range. Unlike velToEnv (which shapes how the note MOVES and can only be heard
 *  once the decay has run), this is audible on the first block of a key press,
 *  which is what makes it read as touch rather than as a volume change.
 *  Default 0 keeps every existing patch bit-identical.                   */
  JUNO_VEL_TO_CUTOFF,


  /*  STREAM structural source setting: stored immediately, promoted at the next
 *  note-on. LIVE is the neutral default and cannot move DCO goldens. REPEAT
 *  loops a stable recent-past capture; REVERSE plays that capture backward once. */
  JUNO_STREAM_MODE,

  /*  Normalized capture length maps linearly to 20..500 ms; default 250 ms.
 *  The fixed maximum is allocated at init, never at note-on or render. */
  JUNO_STREAM_CAPTURE,

  /*  Sine level on the DCO phase, beside saw, pulse, sub and noise.
 *  0 leaves that mix unchanged. A pure sine is the body of a drum. */
  JUNO_SINE,


  /*  Pitch-envelope depth, linear 0..36 semitones. Note-on starts the voice
 *  this far above the played note; the offset then falls to 0 on pitchEnvDecay.
 *  It is added into `semi`, so DCO and SAMPLE both sweep. 0 adds nothing. */
  JUNO_PITCH_ENV,

  /*  Pitch-envelope decay, its own time, not the amplitude envelope's.
 *  t = 0.005 * (2/0.005)^raw, so about 5 ms .. 2 s. Default 0 is the
 *  bottom of that curve, about 5 ms. Depth 0 adds no sweep either way. */
  JUNO_PITCH_ENV_DECAY,

  JUNO_NPARAMS
};

/* Default values, identical to the reference table's `def`. */
static const float juno_param_default[JUNO_NPARAMS] = {
  0.30f, 0.15f, 0.00f, 0.04f,                           /* LFO */
  0.00f, 1.00f, 0.00f, 0.00f,                           /* mod wheel matrix */
  1.00f, 0.30f, 0.22f, 0.00f, 0.50f, 0.15f,             /* DCO */
  0.00f, 1.00f, 0.00f, 0.55f, 0.55f,                    /* VCF */
  0.05f, 0.45f, 0.55f, 0.40f,                           /* ENV */
  /* PERF: glide, polyphony, unison, unisonDetune, velAmount, volume. */
  0.00f, 1.00f, 0.00f, 0.35f, 0.00f, 0.75f,             /* PERF */
  0.00f, 0.00f, 0.35f, 0.35f, 0.45f, 0.00f, 0.00f,      /* FX / DLY, two reserved */
  0.00f, 0.00f,                                         /* send, reserved */
  0.00f,                                                /* DRIVE: 0 = the historical filter drive */
  0.00f,                                                /* VCA/ENV touch: 0 = the envelope as it always was */
  0.00f,                                                /* velToCutoff: 0 = the filter as it always was */
  0.00f, 0.4791666667f,                                 /* STREAM: LIVE, 250 ms; structural at next note-on */
  0.00f,                                                /* SINE: 0 = the DCO mix as it was */
  0.00f, 0.00f,                                         /* PITCH ENV: 0..36 st, decay starts at 0 (~5 ms); depth 0 adds nothing */
};

/* Parameter ids, parallel to the enum. Used by the scenario parser and the
   future VST2 wrapper's params.json generator. */
static const char *const juno_param_name[JUNO_NPARAMS] = {
  "lfoRate", "lfoDelay", "lfoToPitch", "lfoToVcf",
  "mwPitch", "mwVcf", "mwPwm", "mwVca",
  "saw", "pulse", "sub", "noise", "pw", "pwm",
  "hpf", "cutoff", "res", "vcfEnv", "vcfKey",
  "attack", "decay", "sustain", "release",
  "glide", "polyphony", "unison", "unisonDetune", "velAmount", "volume",
  "chorus", "delay", "delayTime", "delayFb", "delayTone", "", "",
  "reverb", "",
  "drive",
  "velToEnv",
  "velToCutoff",
  "streamMode", "streamCapture",
  "sine",
  "pitchEnv", "pitchEnvDecay"
};

#endif /* JUNO_PARAMS_H */
