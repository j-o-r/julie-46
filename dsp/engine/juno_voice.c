/* juno_voice.c — one voice: source -> HPF -> 4-pole ladder LPF -> VCA.
 *
 * Port of Voice.prototype.render in juno-dsp.js. The structure is deliberately
 * kept identical to the reference, block for block, because the golden test
 * compares sample streams. Where the port could be "improved" (compute the
 * filter coefficient per sample, hoist the tanh) it does not, until there is a
 * measurement that says the improvement is worth diverging for.
 */
#include <math.h>
#include <stddef.h>          /* NULL */
#include "juno.h"
#include "juno_params.h"
#include "juno_source.h"
#ifdef JULIE46_DEVICE
#include "plat.h"   /* PLAT_FAR: the sample loop is in RAM, beside the chorus */
#define VOICE_HOT PLAT_RAM_CODE
#define VOICE_NOINLINE __attribute__((noinline))
#else
#define VOICE_HOT
#define VOICE_NOINLINE
#endif

/* The filter is four identical one-poles in series, so the audible -3 dB point
 * sits at this fraction of a single pole's corner. Same constant as the
 * reference CASCADE_CORNER = sqrt(2^(1/4) - 1). */
static const float CASCADE_CORNER = 0.43498f;

/*  Ladder input drive, shared with the reference (juno-dsp.js). A macro rather
 *  than a literal because the goldens need to agree with the JS on these two
 *  numbers, and one definition is one place to look when they disagree. */
#define JUNO_FILTER_DRIVE_AT_1 1.25f
#define JUNO_DRIVE_RANGE       1.5f

void juno_voice_init(JunoVoice *v, float sr, int index) {
  int i;
  v->sr = sr;
  v->index = index;
  v->active = 0;
  v->note = -1;
  v->vel = 1.0f;
  v->serial = 0;
  v->pitch = 60.0f;
  v->targetPitch = 60.0f;
  v->glideCoef = 1.0f;
  v->pitchEnv = 0.0f;
  v->pitchEnvTrig = 0;
  v->gainTrim = 1.0f;
  v->unisonDetune = 0.0f;
  /*  The DCO is built here and the seam is bound to it once, at init.
   *  Nothing rebinds `source` at render time: choosing a source is a note-on
   *  decision (M4 does it in juno_voice_start), not a per-block lookup.     */
  juno_dco_source_init_sr(&v->dcoSource, NULL, sr);
  juno_dco_spread(&v->dcoSource.dco, index);
  juno_rng_init(&v->dcoSource.dco.rng, (int32_t)(0x9e3779b9 + index * 7919));
  v->dcoSource.dco.sawLvl = 1.0f; v->dcoSource.dco.pulseLvl = 0.0f;
  v->dcoSource.dco.subLvl = 0.0f; v->dcoSource.dco.sineLvl = 0.0f;
  v->dcoSource.dco.noiseLvl = 0.0f;
  v->dcoSource.dco.pwBase = 0.5f;
  v->dcoSrc = juno_dco_source_make(&v->dcoSource);
  v->source = &v->dcoSrc;
  juno_env_init(&v->env, sr);
  for (i = 0; i < 4; i++) v->y[i] = JUNO_SC(0.0f);
  v->hpState = JUNO_SC(0.0f);
  v->g = JUNO_SC(0.0f);
  v->k = JUNO_SC(0.0f);
  v->out = v->fadeFrom = 0.0f;
  v->fadeLeft = 0;
  v->sawLvl = 1.0f; v->pulseLvl = 0.0f; v->subLvl = 0.0f;
  v->sineLvl = 0.0f; v->noiseLvl = 0.0f;
  v->ctlReady = 0;
}

void juno_voice_panic(JunoVoice *v) {
  int j;
  v->active = 0;
  v->note = -1;
  v->env.stage = JUNO_ENV_IDLE;
  v->env.remainder = 0.0f;
  v->env.level = JUNO_SC(0.0f);
  for (j = 0; j < 4; j++) v->y[j] = JUNO_SC(0.0f);
  v->hpState = JUNO_SC(0.0f);
  v->g = JUNO_SC(0.0f);
  v->pitchEnv = 0.0f;
  v->pitchEnvTrig = 0;
  v->out = v->fadeFrom = 0.0f;
  v->fadeLeft = 0;
  v->ctlReady = 0;
}

/* 2.90 ms at the FM-1 sample rate. Crossfade from the last audible
 * sample, not from the old envelope. The fourth power lets fast attacks
 * through early and reaches zero with zero slope. Weights sum to one so
 * repeated steals never stack corrections. */
enum { REPLACE_SAMPLES = 128 };

static inline __attribute__((always_inline)) float replacement_sample(JunoVoice *v, float sample) {
  float t = (float)v->fadeLeft * (1.0f / REPLACE_SAMPLES);
  float t2 = t * t;
  float weight = t2 * t2;
  --v->fadeLeft;
  return weight * v->fadeFrom + (1.0f - weight) * sample;
}

void juno_voice_retire(JunoVoice *v) {
  /* Save the scaled output, including any unfinished replacement fade.
   * A second note-on before the next render must see the same sample. */
  float last = v->out;
  juno_voice_panic(v);
  v->out = v->fadeFrom = last;
  if (last != 0.0f) v->fadeLeft = REPLACE_SAMPLES;
}

void juno_voice_start(JunoVoice *v, int note, float vel, uint32_t serial,
                      const float *glideFrom, int alignPhase) {
  if (v->active || v->fadeLeft) juno_voice_retire(v);
  v->note = note;
  /*  Floored at one 7-bit step, NOT at 0: a note that starts has been played.
   *  See JUNO_VELOCITY_MIN in juno.h -- velocity 0 means note-off and is turned
   *  into one before it reaches here, so a 0 arriving at this point is a caller
   *  bug, and the floor makes it a very soft note rather than a silent one.  */
  v->vel = juno_clampf(vel, JUNO_VELOCITY_MIN, 1.0f);
  v->serial = serial;
  v->targetPitch = (float)note + (float)v->unisonDetune;

  v->pitch = glideFrom ? *glideFrom : (float)note;
  v->env.level = JUNO_SC(0.0f);
  /*  The source's note-on. This replaces the voice's one piece of per-source
   *  knowledge (it used to zero the DCO's phase right here), so the voice no
   *  longer names an implementation on the note-on path either.
   *
   *  The pitch the source starts from is the note it is being asked to play.
   *  Bend and LFO are zero at note-on. The pitch envelope is not part of this
   *  start value: it is snapped on the next render, into `semi`, so a sampler
   *  resets at the note and then sweeps with everything else.                 */
  {
    JunoSourceCtl initial;
    v->source = &v->dcoSrc;

    initial.semi     = (float)v->targetPitch;
    initial.lfo      = 0.0f;
    initial.pwmDepth = 0.0f;
    juno_src_start(v->source, note, v->vel, &initial, alignPhase);
  }
  v->active = 1;
  v->pitchEnvTrig = 1;
  juno_env_gate_on(&v->env);
}

void juno_voice_release(JunoVoice *v) {
  juno_env_gate_off(&v->env);
}

/*  The sample loop runs from RAM on the device. Fetched from flash it missed
 *  the 2.90 ms block once a few voices were sounding: the audio interrupt then
 *  ran back to back, `input()` waited seconds, and the watchdog reset the unit.
 *  Chorus and reverb already keep their loops in RAM for the same reason.
 *  Setup stays in its own RAM function so this loop is not sharing registers
 *  with the exp/pow control-rate work. The loop inlines the envelope, the DCO
 *  seam and the oscillators so it never follows `JunoSrc.render` and never
 *  calls out of RAM. Held notes take a second loop with a constant dt.
 *  Filter poles stay in named locals and are never addressed, so the compiler
 *  can keep them in registers. */
VOICE_HOT VOICE_NOINLINE static void voice_run(JunoVoice *v, const float *P, float *buf, int len,
                                float lfoPrev, float lfoNow, float bend, float mw,
                                float lfoDepthPitch, float pwmDepth, float pitchEnvCoef,
                                float hpfCoef, float velGain, float drive, int osCount) {
  JunoEnv *env = &v->env;
  const float invLen = 1.0f / (float)len;
  juno_s y0 = v->y[0], y1 = v->y[1], y2 = v->y[2], y3 = v->y[3];
  juno_s hpState = v->hpState;
  const juno_s g = v->g;
  const juno_s k = v->k;
  const float mwVca = mw * P[JUNO_MW_VCA];
  int i;
  JunoDcoSource *dcoSrc = (JunoDcoSource *)v->source->state;
#ifndef JULIE46_DEVICE
  (void)dcoSrc;
#endif

  for (i = 0; i < len; i++) {
    float envv = juno_env_tick(env);
    float lfo = lfoPrev + (lfoNow - lfoPrev) * ((float)i * invLen);
    JunoSourceCtl src;
    float x;
    src.lfo      = lfo;
    src.pwmDepth = pwmDepth;
    v->pitch += (v->targetPitch - v->pitch) * v->glideCoef;
    src.semi     = (float)(v->pitch + (float)bend
                         + (float)(lfo * lfoDepthPitch * 7.0f)
                         + v->pitchEnv);
    v->pitchEnv += (0.0f - v->pitchEnv) * pitchEnvCoef;
#ifdef JULIE46_DEVICE
    x = juno_dco_source_sample(dcoSrc, &src);
#else
    juno_src_render(v->source, &x, 1, &src);
#endif
    x *= 0.35f;
    hpState += hpfCoef * ((juno_s)x - hpState);
    x -= (float)hpState;

    float acc;
    float u = juno_fast_tanh(x * drive - (float)(k * y3));
    y0 += g * ((juno_s)u - y0); u = (float)y0;
    y1 += g * ((juno_s)u - y1); u = (float)y1;
    y2 += g * ((juno_s)u - y2); u = (float)y2;
    y3 += g * ((juno_s)u - y3); u = (float)y3;
    acc = u;
    /*  A constant trip count lets the compiler keep the 1x path as cheap as
     *  the old JUNO_OS=1 loop. A runtime for-loop made eight pad voices miss
     *  the 2.90 ms block even while they stayed at 1x. */
    if (osCount > 1) {
      u = juno_fast_tanh(x * drive - (float)(k * y3));
      y0 += g * ((juno_s)u - y0); u = (float)y0;
      y1 += g * ((juno_s)u - y1); u = (float)y1;
      y2 += g * ((juno_s)u - y2); u = (float)y2;
      y3 += g * ((juno_s)u - y3); u = (float)y3;
      acc = (acc + u) * 0.5f;
    }

    float mwGain = 1.0f - mwVca * 0.5f * (0.5f + 0.5f * lfo);
    float sample = acc * envv * velGain * mwGain * 0.55f * v->gainTrim;
    if (v->fadeLeft) sample = replacement_sample(v, sample);
    buf[i] += sample;
    v->out = sample;
  }
  v->y[0] = y0; v->y[1] = y1; v->y[2] = y2; v->y[3] = y3;
  v->hpState = hpState;
}

#ifdef JULIE46_DEVICE
VOICE_HOT VOICE_NOINLINE static void voice_run_held(JunoVoice *v, float *buf, int len,
                                float lfoPrev, float lfoNow, float pwmDepth, float heldDt,
                                float hpfCoef, float velGain, float drive, float mwVca,
                                int osCount) {
  JunoEnv *env = &v->env;
  const float invLen = 1.0f / (float)len;
  juno_s y0 = v->y[0], y1 = v->y[1], y2 = v->y[2], y3 = v->y[3];
  juno_s hpState = v->hpState;
  const juno_s g = v->g;
  const juno_s k = v->k;
  JunoDco *dco = &((JunoDcoSource *)v->source->state)->dco;
  int i;

  for (i = 0; i < len; i++) {
    float envv = juno_env_tick(env);
    float lfo = lfoPrev + (lfoNow - lfoPrev) * ((float)i * invLen);
    float x = juno_dco_next(dco, heldDt, lfo, pwmDepth);
    x *= 0.35f;
    hpState += hpfCoef * ((juno_s)x - hpState);
    x -= (float)hpState;

    float acc;
    float u = juno_fast_tanh(x * drive - (float)(k * y3));
    y0 += g * ((juno_s)u - y0); u = (float)y0;
    y1 += g * ((juno_s)u - y1); u = (float)y1;
    y2 += g * ((juno_s)u - y2); u = (float)y2;
    y3 += g * ((juno_s)u - y3); u = (float)y3;
    acc = u;
    if (osCount > 1) {
      u = juno_fast_tanh(x * drive - (float)(k * y3));
      y0 += g * ((juno_s)u - y0); u = (float)y0;
      y1 += g * ((juno_s)u - y1); u = (float)y1;
      y2 += g * ((juno_s)u - y2); u = (float)y2;
      y3 += g * ((juno_s)u - y3); u = (float)y3;
      acc = (acc + u) * 0.5f;
    }

    float mwGain = 1.0f - mwVca * 0.5f * (0.5f + 0.5f * lfo);
    float sample = acc * envv * velGain * mwGain * 0.55f * v->gainTrim;
    if (v->fadeLeft) sample = replacement_sample(v, sample);
    buf[i] += sample;
    v->out = sample;
  }
  v->y[0] = y0; v->y[1] = y1; v->y[2] = y2; v->y[3] = y3;
  v->hpState = hpState;
}
#endif

VOICE_HOT void juno_voice_render(JunoVoice *v, const float *P, float *buf, int len,
                       float lfoPrev, float lfoNow,
                       float bend, float mw,
                       float velAmount, float velToEnv) {
  const float sr = v->sr;
  JunoEnv *env = &v->env;
  int i;

  /* An immediate note-off can end the new envelope before the old
   * contribution fades. Finish that fade without running the oscillator. */
  if (!v->active) {
    for (i = 0; i < len && v->fadeLeft; ++i) {
      v->out = replacement_sample(v, 0.0f);
      buf[i] += v->out;
    }
    if (!v->fadeLeft) v->out = 0.0f;
    return;
  }

  /* --- envelope, re-set once per control block (as the reference does) ---
   *
   *  VELOCITY -> ENVELOPE. `sustain` is the envelope's CEILING, not just its
   *  plateau: juno_env_set() uses it as the decay target (juno_env.c), so
   *  scaling it scales how far the envelope travels at all -- and velocity
   *  therefore reaches the filter through VCF_ENV, not only the VCA. That is
   *  what `velAmount` alone cannot do: it scales the level of a fixed shape.
   *
   *  At velToEnv = 0 the factor is exactly 1.0f (1 - 0 + 0*vel, and 1.0f * s is
   *  exact in IEEE float), so every patch that does not ask for the feature
   *  renders bit-identically to the voice before it existed. Proved by rendering
   *  the golden plan from the pre-velToEnv engine and cmp(1)-ing all 19 files:
   *  19 of 19 byte-identical. NOTE that `just check` alone would NOT have shown
   *  a small slip -- tools/golden/compare.js compares with a 1e-4 tolerance, and
   *  a 0.99999 factor passes all 19 renders. Measured. What holds the claim is
   *  the EXACT assertion in tools/engine_test.c ("...exactly the SUSTAIN
   *  parameter"), which a tolerance cannot express, plus this comment so the
   *  next reader does not trust the tolerance with more than it can carry.
   *
   *  Sustain ONLY. Scaling the peak or the decay TIME instead would make a soft
   *  note quieter-but-identically-shaped, or slower, and neither is what a
   *  player means by touch: a soft note should be duller, which is a lower
   *  ceiling under the same contour. `v->vel` is already clamped to 0..1 at
   *  juno_voice_start().                                                    */
  {
    float envAmount = 1.0f - velToEnv + velToEnv * v->vel;
    float sustain = (float)(P[JUNO_SUSTAIN] * envAmount);
    if (!v->ctlReady || P[JUNO_ATTACK] != v->cAttack || P[JUNO_DECAY] != v->cDecay
        || sustain != v->cSustain || P[JUNO_RELEASE] != v->cRelease
        || v->vel != v->cVel || velToEnv != v->cVelToEnv) {
      juno_hot_env_set(env,
                   (float)juno_hot_expmap(P[JUNO_ATTACK],  0.001f, 6.0f),
                   (float)juno_hot_expmap(P[JUNO_DECAY],   0.004f, 12.0f),
                   sustain,
                   (float)juno_hot_expmap(P[JUNO_RELEASE], 0.004f, 12.0f));
      v->cAttack = P[JUNO_ATTACK];
      v->cDecay = P[JUNO_DECAY];
      v->cSustain = sustain;
      v->cRelease = P[JUNO_RELEASE];
      v->cVel = v->vel;
      v->cVelToEnv = velToEnv;
    }
  }

  /* --- glide --- */
  if (!v->ctlReady || P[JUNO_GLIDE] != v->cGlide) {
    float glideT = (float)juno_hot_expmap(P[JUNO_GLIDE], 0.001f, 2.0f);
    v->glideCoef = (P[JUNO_GLIDE] < 0.002f)
                 ? 1.0f
                 : (1.0f - juno_dco_expf(-1.0f / (sr * glideT)));
    v->cGlide = P[JUNO_GLIDE];
  }

  /*  Pitch envelope. One decay of its own, retriggered by note-on, added into
   *  `semi` below. The snap happens before the sample loop so the first sample
   *  of the hit is the top of the sweep, and the fall is applied after that
   *  sample is used. Depth 0 snaps to 0 and stays there. */
  float pitchEnvCoef;
  {
    if (!v->ctlReady || P[JUNO_PITCH_ENV_DECAY] != v->cPitchDecay) {
      float decayT = (float)juno_hot_expmap(P[JUNO_PITCH_ENV_DECAY],
                                          JUNO_PITCH_ENV_DECAY_LO,
                                          JUNO_PITCH_ENV_DECAY_HI);
      v->cPitchDecay = P[JUNO_PITCH_ENV_DECAY];
      v->cPitchCoef = 1.0f - juno_dco_expf(-1.0f / (sr * decayT));
    }
    pitchEnvCoef = v->cPitchCoef;
    if (v->pitchEnvTrig) {
      v->pitchEnv = (float)P[JUNO_PITCH_ENV] * (float)JUNO_PITCH_ENV_SEMITONES;
      v->pitchEnvTrig = 0;
    }
  }

  /* --- mod matrix --- */
  {
    float lfoDepthPitch = juno_clampf(P[JUNO_LFO_TO_PITCH] + mw * P[JUNO_MW_PITCH] * 0.7f, 0.0f, 1.0f);
    float lfoDepthVcf = juno_clampf(P[JUNO_LFO_TO_VCF], 0.0f, 1.0f);
    float mwOct  = mw * P[JUNO_MW_VCF] * 4.0f;
    float baseHz;
    if (!v->ctlReady || P[JUNO_CUTOFF] != v->cCutoff) {
      v->cCutoff = P[JUNO_CUTOFF];
      v->cBaseHz = juno_hot_expmap(P[JUNO_CUTOFF], 20.0f, 16000.0f) * (float)(1.0f / CASCADE_CORNER);
    }
    baseHz = v->cBaseHz;
    float keyOct = P[JUNO_VCF_KEY] * (float)(v->pitch - 60.0f) / 12.0f;
    float envOct = P[JUNO_VCF_ENV] * 7.0f;
    /*  VELOCITY -> CUTOFF, and the sign is the whole design: ZERO at full
     *  velocity, NEGATIVE below it. So a hard note plays exactly what the Cutoff
     *  knob says -- the knob's setting is respected at 100%, structurally rather
     *  than by a clamp -- and the parameter can only DEEPEN the filter on softer
     *  notes, never open it past what the player set.
     *
     *  Five octaves at the bottom of the velocity range, where 1/127 is the
     *  softest a note-on can be (JUNO_VELOCITY_MIN; 0 is note-off). Measured on
     *  high-pass 0.10, cutoff 0.42 and resonance 0.22, a 14/127 key press against 127/127: spectral centroid
     *  1331 Hz against 1824 Hz inside the first 30 ms, i.e. a soft note is
     *  audibly duller FROM THE FIRST BLOCK.
     *
     *  THAT LAST PART IS WHY THIS IS NOT velToEnv. velToEnv scales the
     *  envelope's ceiling, and the envelope attacks to full whatever the
     *  velocity, so its effect arrives only as the decay runs -- measured at
     *  1604 Hz against 1824 Hz, and inaudible on a tap shorter than the decay.
     *  This one is a per-block filter offset, so it is there immediately. It is
     *  also a DIFFERENT axis, not a better version: velToEnv shapes how the note
     *  moves, this shapes where it starts. They stack, and both default to 0.
     *
     *  A per-block value, not per-sample: `v->vel` is fixed for the note, env
     *  and key are already per-block quantities here, and the coefficient is
     *  smoothed once per block by the pole below. Nothing stair-steps.       */
    float velOct = P[JUNO_VEL_TO_CUTOFF] * (v->vel - 1.0f) * 5.0f;
    float cutHz  = baseHz * (float)juno_dco_exp2f((float)(envOct * (float)env->level + keyOct + mwOct
                                                  + velOct
                                                  + lfoNow * lfoDepthVcf * 3.0f));
    int osCount = JUNO_OS;
#ifdef JULIE46_DEVICE
    /*  1x is stable while resonance is modest or the ladder is not wide
     *  open. Above that the same poles ring at Nyquist, which is the
     *  factory plucked attack. 2x only on those voices keeps eight pad
     *  voices inside the 2.90 ms block. */
    {
      float fc1 = juno_clampf(cutHz, 10.0f, (float)(sr * 0.45f));
      float g1 = 1.0f - juno_dco_expf(-JUNO_TAU * fc1 / sr);
      osCount = (P[JUNO_RES] >= 0.28f && g1 >= 0.75f) ? 2 : 1;
    }
#endif
    float fcHi   = (float)(sr * (float)osCount * 0.45f);
    float fc     = juno_clampf(cutHz, 10.0f, fcHi);
    float gTarget = 1.0f - juno_dco_expf(-JUNO_TAU * (float)fc / (sr * (float)osCount));
    /* one-pole smoothing of the coefficient, once per block, as in the reference */
    v->g += (juno_s)((gTarget - (float)v->g) * 0.6f);

    v->k = (juno_s)((float)P[JUNO_RES] * 4.2f);

    /* --- per-block constants --- */
    v->sawLvl   = P[JUNO_SAW];
    v->pulseLvl = P[JUNO_PULSE] * 0.8f;
    v->subLvl   = P[JUNO_SUB];
    v->sineLvl  = P[JUNO_SINE];
    v->noiseLvl = P[JUNO_NOISE];
    v->dcoSource.dco.sawLvl = v->sawLvl;
    v->dcoSource.dco.pulseLvl = v->pulseLvl;
    v->dcoSource.dco.subLvl = v->subLvl;
    v->dcoSource.dco.sineLvl = v->sineLvl;
    v->dcoSource.dco.noiseLvl = v->noiseLvl;

    {
      float pwmDepth = juno_clampf(P[JUNO_PWM] + mw * P[JUNO_MW_PWM], 0.0f, 1.0f);
      v->dcoSource.dco.pwBase = juno_clampf(P[JUNO_PW], 0.05f, 0.95f);

      juno_s hpfCoef;
      if (!v->ctlReady || P[JUNO_HPF] != v->cHpf) {
        float hpfHz = juno_hot_expmap(P[JUNO_HPF], 8.0f, 900.0f);
        v->cHpf = P[JUNO_HPF];
        v->cHpfCoef = 1.0f - juno_dco_expf(-JUNO_TAU * (float)hpfHz / sr);
      }
      hpfCoef = (juno_s)v->cHpfCoef;
      float velGain  = 1.0f - velAmount + velAmount * v->vel;
      /*  Ladder input drive. FILTER_DRIVE_AT_1 is the value this was hardcoded to
       *  before the drive control existed, and drive 0 maps to exactly it, so a
       *  patch saved yesterday sounds identical today (verified bit-identical
       *  against the pre-drive engine, not merely close).
       *
       *  The drive pushes the LADDER's input, not the output stage. The tanh sits
       *  inside the four-pole feedback path, so what it distorts is then shaped by
       *  the same poles that make the note and it beats against the resonance --
       *  the filter's own nonlinearity being used, rather than a saturator bolted
       *  on after it.
       *
       *  Squared so the useful range is spread over the travel instead of all
       *  landing in the first third, once tanh's knee is crossed.              */
      const float drive = JUNO_FILTER_DRIVE_AT_1
                        + P[JUNO_DRIVE] * P[JUNO_DRIVE] * JUNO_DRIVE_RANGE;
#ifdef JULIE46_DEVICE
      /* Held notes with no glide, vibrato or pitch envelope keep one dt for
       * the whole control block. The DCO sample is then bit-identical to the
       * per-sample exp2, and eight voices stop paying that exp2 16 times. */
      if ((v->glideCoef >= 1.0f) && (v->pitch == v->targetPitch)
          && (lfoDepthPitch == 0.0f) && (v->pitchEnv == 0.0f)) {
        JunoDcoSource *dcoSrc = (JunoDcoSource *)v->source->state;
        float semi = (float)(v->pitch + (float)bend);
        juno_s hz = JUNO_SC(440.0f) * juno_dco_exp2f((semi - 69.0f) / 12.0f);
        float heldDt = juno_clampf((float)(hz / (juno_s)dcoSrc->sr), 1e-7f, 0.49f);
        voice_run_held(v, buf, len, lfoPrev, lfoNow, pwmDepth, heldDt,
                       (float)hpfCoef, velGain, drive, mw * P[JUNO_MW_VCA],
                       osCount);
      } else
#endif
      voice_run(v, P, buf, len, lfoPrev, lfoNow, bend, mw,
                lfoDepthPitch, pwmDepth, pitchEnvCoef,
                (float)hpfCoef, velGain, drive, osCount);
    }
  }

  v->ctlReady = 1;
  if (env->stage == JUNO_ENV_IDLE) { v->active = 0; v->note = -1; }
}
