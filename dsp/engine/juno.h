/* juno.h — Juno-DSP core, C port of juno106/src/juno-dsp.js.
 *
 * Scope of this file set (M1): the per-voice signal path and the chorus.
 * Reverb, delay and the multitrack/mixer layer follow in M2.
 *
 * Determinism: no malloc in the audio path, no time(), no rand(), no libm.
 * Math is fastmath.h. Two runs on the same input produce the same samples
 * on the host and on the device.
 *
 * One precision. Sample state, coefficients, glide and pitch are float
 * (juno_real.h). There is no double path.
 */
#ifndef JUNO_H
#define JUNO_H

#include <stdint.h>
#include "juno_real.h"
#include "juno_params.h"
#include "juno_seam.h"

#ifdef __cplusplus
extern "C" {
#endif

#define JUNO_TAU   6.283185307179586476925286766559f
#define JUNO_CTRL  16          /* control-rate block, samples (reference CTRL) */
#define JUNO_OS    2           /* filter oversampling factor */
/*  Host always runs the ladder at 2x. The device drops to 1x while the
 *  ladder is stable, and returns to 2x when resonance and cutoff would
 *  ring at Nyquist. Always-on 2x missed the 2.90 ms block with eight
 *  voices and all FX; always-on 1x made the factory plucked voice buzz
 *  on a fast attack. */
#define JUNO_MAX_VOICES 6
/*  Notes sounding at once. The engine has six voice slots, and a unison stack
 *  may use them, but a fifth key steals. More than four notes at once is where
 *  the pad starts to stutter. */
#define JUNO_MAX_NOTES 4

/*  The polyphony knob, as a note count. 1 + round(value*5) still spans the
 *  old 1..6 range; anything above JUNO_MAX_NOTES is 4. */
static inline int juno_polyphony_notes(float value) {
  int notes = 1 + (int)(value * 5.0f + 0.5f);
  if (notes < 1) notes = 1;
  if (notes > JUNO_MAX_NOTES) notes = JUNO_MAX_NOTES;
  return notes;
}

/*  STRUCTURAL PARAMETERS change the shape of the voice pool. With held
 *  keys, wait until the next note-on before changing that shape.
 *
 *  TWO IDs, and the list lives HERE rather than in a host's realtime routing,
 *  the browser page, the ABI or a program-change entry point. Those are four
 *  places that would each have to agree; juno_state.h has a paragraph about what
 *  happens when two lists describe one fact (`soloVoice` disagreeing with
 *  `unison`, reported as "I cannot hear max 2 voices"). This function is the
 *  single source of truth; a second list is a second answer.
 *
 *  WHAT IS NOT ON THE LIST, and why, since "structural" invites expansion:
 *    unisonDetune  changes the pitch of voices in an EXISTING stack. Audible at
 *                  once, which is what a knob sweep wants, and it has no pool to
 *                  reshape. Measured: a stack's targetPitch does not move at all
 *                  until the next note, so a deferral would only make a knob
 *                  silent -- see T5 in TODO.md.
 *  If one of these turns out to need it, add it HERE and the law in
 *  juno_engine.c applies to it without a second edit.                       */
int juno_param_is_structural(int id);

/*  THE SMALLEST VELOCITY THAT IS STILL A NOTE-ON: one 7-bit MIDI step.
 *
 *  A real keyboard sends note-off as 0x9n with velocity 0, so velocity 0 does
 *  not mean "silently played" -- it means "not being played". The mapping from
 *  a 7-bit velocity v to 0..1 is v/127, which makes 0 the only value that can
 *  land on exactly 0.0, so the two meanings divide cleanly if and only if a
 *  note-on that arrives with velocity 0 is turned into a note-off instead of
 *  being stored.
 *
 *  That turn happens at whichever entry point knows about MIDI: juno_abi_note_on
 *  for a host, and the MIDI reader on the device. This constant is the floor
 *  that applies once a note-on HAS been decided -- a note-on that is still a
 *  note-on carries at least one countable step, so `vel` is 1/127..1 and never
 *  0. Without it a host that is correct at the ABI level (0 = off) and then
 *  hands the engine 1/127 gets 0.0079 through one path and 0.0 through another,
 *  and the same lie appears in two dialects.
 *
 *  It also keeps a later velocity->envelope amount honest: scaling an envelope
 *  ceiling by 0 would not be a quiet note, it would be a closed filter.        */
#define JUNO_VELOCITY_MIN (1.0f / 127.0f)

/*  Pitch envelope. Depth is linear in semitones (three octaves). Decay is the
 *  same exponential map as the panel: 0.005 * (2/0.005)^raw seconds. */
#define JUNO_PITCH_ENV_SEMITONES 36.0f
#define JUNO_PITCH_ENV_DECAY_LO  0.005f
#define JUNO_PITCH_ENV_DECAY_HI  2.0f

#define JUNO_OK   0
#define JUNO_ERR (-1)

/*  The voice derives ONE pitch value per sample:
 *
 *      semi = pitch + bend + lfo * depth * 7 + pitchEnv
 *
 *  `pitchEnv` is a per-voice offset in semitones. Note-on sets it from the
 *  pitch-envelope depth (0..JUNO_PITCH_ENV_SEMITONES) and each sample falls
 *  toward 0 on that envelope's own decay. Depth 0 keeps the offset at 0.
 *
 *  Each source turns `semi` into its own read/step rate:
 *
 *      DCO:     dt   = 440 * 2^((semi-69)/12) / sr        (phase per sample)
 *      SAMPLER: inc  = 2^((semi-root)/12) * (sampleRate/sr)  (frames per sample)
 *
 *  A sampler therefore inherits glide, bend, vibrato, the pitch envelope and
 *  key-follow for free by
 *  reading the same `semi`. Do NOT pass `dt` to a sampler: folding the DCO's
 *  dt into an absolute read rate double-counts pitch (see poc/sampler-feasibility.js).
 *  The seam below encodes that rule so it cannot be got wrong.
 *
 *  It used to be declared here as `Osc` and, differently, in juno_source.h.
 *  Two definitions of one interface is how a seam rots -- neither was used by
 *  the voice, so nothing caught the drift. There is now one definition, and
 *  it is this one.                                                          */

/* ------------------------------------------------------------------------- */
/*  Small shared helpers (reference: clamp / expMap / fastTanh / polyBlep)    */
/* ------------------------------------------------------------------------- */

static inline __attribute__((always_inline)) float juno_clampf(float x, float a, float b) {
  return x < a ? a : (x > b ? b : x);
}

/* normalised 0..1 -> lo..hi, exponential; reference expMap() */
static inline float juno_expmap(float x, float lo, float hi) {
  x = juno_clampf(x, 0.0f, 1.0f);
  return lo * (float)fm_powf((float)(hi / lo), (float)x);
}

/* Rational tanh approximation, <0.1% error to |x|<2. Reference fastTanh(). */
static inline __attribute__((always_inline)) float juno_fast_tanh(float x) {
  if (x < -3.0f) return -1.0f;
  if (x >  3.0f) return  1.0f;
  float x2 = x * x;
  return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

/* polyBLEP residual for band-limited saw/square. Reference polyBlep(). */
static inline __attribute__((always_inline)) float juno_polyblep(float t, float dt) {
  if (dt <= 0.0f || dt >= 0.5f) return 0.0f;
  if (t < dt) { float a = t / dt; return a + a - a * a - 1.0f; }
  if (t > 1.0f - dt) { float b = (t - 1.0f) / dt; return b * b + b + b + 1.0f; }
  return 0.0f;
}

/* xorshift32 — deterministic noise, safe on the audio thread. Reference Rng(). */
typedef struct { int32_t s; } JunoRng;

static inline void juno_rng_init(JunoRng *r, int32_t seed) {
  r->s = seed ? seed : (int32_t)0x2545f491u;
}

static inline __attribute__((always_inline)) float juno_rng_next(JunoRng *r) {
  int32_t x = r->s;
  x ^= (int32_t)((uint32_t)x << 13);
  x ^= (int32_t)((uint32_t)x >> 17);
  x ^= (int32_t)((uint32_t)x << 5);
  r->s = x;
  return (float)((float)x * 4.656612873077393e-10f);
}

/* ------------------------------------------------------------------------- */
/*  ADSR — exponential segments, retriggers from the current level            */
/* ------------------------------------------------------------------------- */

enum { JUNO_ENV_IDLE = 0, JUNO_ENV_ATTACK, JUNO_ENV_DECAY, JUNO_ENV_RELEASE };

typedef struct {
  float sr;
  int stage;
  juno_s level;
  juno_s remainder;  /* part of the last step lost to float rounding */
  juno_s sustain;
  juno_s ca, cd, cr;
} JunoEnv;

void juno_env_init(JunoEnv *e, float sr);
void juno_env_set(JunoEnv *e, float a, float d, float s, float r);
static inline void juno_env_gate_on(JunoEnv *e) {
  e->remainder = 0.0f;
  e->stage = JUNO_ENV_ATTACK;
}
static inline void juno_env_gate_off(JunoEnv *e) {
  if (e->stage != JUNO_ENV_IDLE) {
    e->remainder = 0.0f;
    e->stage = JUNO_ENV_RELEASE;
  }
}
static inline int  juno_env_is_idle(const JunoEnv *e) { return e->stage == JUNO_ENV_IDLE; }
/* Body is static inline in juno_hot.h so the RAM voice loop can inline it. */

/* ------------------------------------------------------------------------- */
/*  DCO — saw + pulse(PWM) + sub-octave + sine + noise                        */
/* ------------------------------------------------------------------------- */

/*  Oscillator phase is a 32-bit cycle counter. The add is an integer add. */
typedef uint32_t juno_cyc;

typedef struct {
  juno_cyc phase;
  juno_cyc subPhase;
  JunoRng rng;
  float sawLvl, pulseLvl, subLvl, sineLvl, noiseLvl;
  float pwBase;
} JunoDco;

void juno_dco_init(JunoDco *d, int voiceIndex);
void juno_dco_spread(JunoDco *d, int voiceIndex);
/* One sample. `dt` is phase-per-sample, `lfo` modulates pulse width.
 * Body is static inline in juno_hot.h. */

/*  The DCO's state as seen through the seam. Defined here rather than in
 *  juno_source.h because the voice embeds one by value, and a voice that had
 *  to include a source implementation to be declared would invert the layering
 *  it is the point of the seam to protect.                                  */
typedef struct {
  JunoDco dco;
  float  sr;
} JunoDcoSource;

/* ------------------------------------------------------------------------- */
/*  Voice                                                                     */
/* ------------------------------------------------------------------------- */

typedef struct JunoVoice JunoVoice;

struct JunoVoice {
  float sr;
  int    index;
  int    active;
  int    note;
  float  vel;
  uint32_t serial;
  /* Pitch is semitones, in the same float as the rest of the engine. */
  float pitch;          /* current, after glide */
  float targetPitch;    /* note + unison detune */
  float glideCoef;
  float pitchEnv;       /* semitones above the note, falling toward 0 */
  int    pitchEnvTrig;   /* note-on: snap pitchEnv to the depth on the next render */
  float  gainTrim;
  float  unisonDetune;

  /*  The source. `dcoSource`/`dcoSrc` are M1's concrete implementation and
   *  `source` is the seam the render loop actually calls; at M4 `source`
   *  points at a sampler and nothing else here changes.
   *
   *  No scratch buffers: the source is called per SAMPLE, because pitch moves
   *  per sample (glide, bend, vibrato). Buffering the control values into an
   *  array and rendering the source in a batch measured 12% slower for
   *  6 voices -- the extra pass and the stores were pure cost, since a source
   *  can never batch pitch anyway.                                          */
  JunoDcoSource dcoSource;
  JunoSrc       dcoSrc;
  JunoSrc      *source;

  JunoEnv env;

  /* filter state */
  juno_s y[4];
  juno_s hpState;
  juno_s g;
  juno_s k;
  float  out;            /* last contribution to the mono sum, including gain and fade */
  float  fadeFrom;       /* contribution at the most recent slot replacement */
  int    fadeLeft;       /* not a held key; can outlive a very short gate */

  /* per-voice parameter snapshot, refreshed once per block */
  float sawLvl, pulseLvl, subLvl, sineLvl, noiseLvl;

  /* Last control-rate inputs. Unchanged knobs skip the exp/pow setup. */
  int    ctlReady;
  float  cAttack, cDecay, cSustain, cRelease, cVel, cVelToEnv;
  float  cGlide, cPitchDecay, cPitchCoef;
  float  cCutoff, cBaseHz, cHpf, cHpfCoef;
};

void juno_voice_init(JunoVoice *v, float sr, int index);
void juno_voice_start(JunoVoice *v, int note, float vel, uint32_t serial,
                      const float *glideFrom, int alignPhase);
void juno_voice_release(JunoVoice *v);
/* Free the slot now but taper its last contribution, as on a steal. */
void juno_voice_retire(JunoVoice *v);
/* Silence this voice now: envelope, filter and pitch envelope. The DCO
 * phase is left where it is. */
void juno_voice_panic(JunoVoice *v);

/* Render `len` samples of this voice into a mono buffer (added, not replaced).
 * This is the seam the sampler will replace at M4: everything except the
 * oscillator is already source-agnostic. */
void juno_voice_render(JunoVoice *v, const float *params, float *buf, int len,
                       float lfoPrev, float lfoNow,
                       float bend, float modWheel,
                       float velAmount, float velToEnv);

/* ------------------------------------------------------------------------- */
/*  BBD-style chorus (two independent lines, as on the hardware)              */
/* ------------------------------------------------------------------------- */

typedef struct {
  float sr;
  int    size;
  float *bufA;
  float *bufB;
  int    w;
  juno_s phaseA, phaseB;
  juno_s lpL, lpR;
  int    mode;
  juno_s mixA, mixB, dryMix;
  juno_s lpCoef;
  juno_s baseA, baseB;
  int    primed;          /* buffers allocated and cleared */
  float *halfMono, *halfL, *halfR;
  int    halfCap;
} JunoChorus;

int  juno_chorus_init(JunoChorus *c, float sr);
void juno_chorus_free(JunoChorus *c);
void juno_chorus_set_mode(JunoChorus *c, int mode);
void juno_chorus_process(JunoChorus *c, const float *mono, int n,
                         float *outL, float *outR);

/* ------------------------------------------------------------------------- */
/*  Engine — the voices of ONE strip, and nothing else                         */
/*                                                                             */
/*  The engine renders a MONO core. It holds no chorus, no pan and no output   */
/*  stage: those live on the strip (mixer.h), because a strip is one audio     */
/*  track and the chorus is what turns that track into a panned stereo pair.   */
/*                                                                             */
/*  The Juno's own output stage (tanh(volume^2 * 1.6 * x) * 0.95) is deliberately */
/*  NOT here. The reference applies it to the stereo pair *after* the chorus,   */
/*  and tanh is nonlinear on the wet path, so applying it before the chorus     */
/*  would move every golden by ~3.6% rms (measured). The strip's order is       */
/*  delay -> chorus -> pan -> volume/clip -> reverb -> bus. The delay is mono   */
/*  and sits before the chorus; the reverb is still stereo and sits after.      */
/*                                                                             */
/*  `width` is the strip's track count: 1 when the chorus is off, 2 when it is  */
/*  on, because a mode-0 chorus is a bit-exact pass-through and a chorus is    */
/*  what creates the second channel. mix_pan() consumes it.                    */
/* ------------------------------------------------------------------------- */

typedef struct {
  float sr;
  float  params[JUNO_NPARAMS];

  /* control-rate LFO state, shared by all voices */
  float lfoPhase;
  float lfoDelayPhase;
  float  lfo, lfoPrev;

  /* performance state */
  float  modWheel;
  float  bend;            /* semitones */

  int    unison;          /* 0 = off, else count: the pool IN FORCE        */

  /*  THE POOL ASKED FOR, when it is not the pool in force. `juno_engine_set_param`
   *  stores into `params` and into these two, and `juno_engine_note_on` PROMOTES
   *  them before allocating the next note. Two ints
   *  rather than a general `pendingParams[]` + mask: the structural set is two
   *  ids (juno_param_is_structural), and a general mechanism with two users is a
   *  mechanism whose edge cases are untested. It grows when the third id arrives,
   *  not before.
   *
   *  `polyphonyWanted` is the note count, `unisonWanted` the stack size, in the
   *  same units as `polyphony` and `unison` above -- NOT the normalised
   *  parameter, so promotion cannot get the 1 + round(v*5) law wrong twice.
   *
   *  A -1 in either means "the parameter has not been asked to change", so a
   *  promotion is skipped unless something is actually pending.             */
  int    polyphonyWanted;
  int    unisonWanted;

  /*  The most distinct notes this engine may hold at once, 1..JUNO_MAX_NOTES.
   *  Derived from JUNO_POLYPHONY by juno_engine_set_param, so there is one
   *  source of truth and no second setter to forget. UNISON MAY EXCEED IT:
   *  unison is voices-per-note, this is notes-at-once, and the mono-unison bass
   *  is 1 note of 4 voices.                                                  */
  int    polyphony;
  uint32_t serial;
  float lastPitch;
  int    haveLastPitch;
  int    sustainPedal;
  int    sustained[128];

  JunoVoice voices[JUNO_MAX_VOICES];

  int    width;           /* 1 = mono (chorus off), 2 = stereo (chorus on) */

  float *mono;            /* scratch, >= block size */
  int    monoCap;
} JunoEngine;

int  juno_engine_init(JunoEngine *e, float sr, int maxBlock);
/*  The third argument is ignored. This build has no LIVE stream. */
int  juno_engine_init_budget(JunoEngine *e, float sr, int maxBlock, int stream);
void juno_engine_free(JunoEngine *e);
void juno_engine_set_param(JunoEngine *e, int id, float value);

/* A held key defers structural changes until the next note-on. Release
 * tails and short retirement fades are audible but do not defer changes. */
int  juno_engine_pool_is_busy(const JunoEngine *e);
void juno_engine_promote_structural(JunoEngine *e);
float juno_engine_get_param(const JunoEngine *e, int id);
void juno_engine_note_on(JunoEngine *e, int note, float vel);
void juno_engine_note_off(JunoEngine *e, int note);
void juno_engine_all_notes_off(JunoEngine *e);
void juno_engine_panic(JunoEngine *e);
int  juno_engine_any_active(const JunoEngine *e);

/*  Render `n` frames of the mono voice core into `mono`.
 *
 *  TWO CONTRACTS, both enforced with JUNO_ERR rather than assumed:
 *    n <= maxBlock          otherwise the buffers would have to grow
 *    n % JUNO_CTRL == 0     otherwise the control-rate grid moves and the same
 *                           music renders differently at a different block size
 *
 *  The second is what makes "in sync" answerable: with it, the audio is a function
 *  of the sample stream alone, so two engines fed the same events agree exactly
 *  whatever their hosts are doing. Violating it is not a small difference --
 *  measured 2.5e-3 against a 128-frame render, and 1.8e-1 per-sample.          */
int  juno_engine_render(JunoEngine *e, float *mono, int n);

/*  Same, as the identical pair the reference's chorus would see: L == R.
 *  This is only what a strip feeds its chorus, and it exists for one reason --
 *  it is bit-identical to the reference when no pan is applied. Panning the
 *  pair first and chorusing after does NOT reproduce the reference: the chorus
 *  is nonlinear on its wet path, and the order costs 3.6% rms (measured).     */
int  juno_engine_render_stereo(JunoEngine *e, float *outL, float *outR, int n);

/* 1 when the chorus mode is off, 2 otherwise. The strip's track count. */
int  juno_engine_width(const JunoEngine *e);

#include "juno_hot.h"

#ifdef __cplusplus
}
#endif

#endif /* JUNO_H */
