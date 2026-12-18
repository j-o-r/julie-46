/* mixer.h — strips, pan and the master bus.
 *
 * The architecture in one rule: a strip is ONE audio track. It renders mono
 * from a JunoEngine, and the PAN at the end of it is the only place audio
 * becomes stereo. The master bus is the only thing that reaches the device.
 *
 *   strip:  engine (mono)                       <- one track
 *           -> delay (one line)                 <- mono; the echoes belong to the voice
 *           -> chorus, per strip                <- off: mono, on: creates the pair
 *           -> pan (equal power; splits)        <- mono -> stereo, here and only here
 *           -> volume, level and independent room send
 *   bus:    unsent dry + one shared stereo room return
 *   master: tape -> compressor -> limiter -> outL / outR
 *
 * WHY THE CHORUS SITS AT THE PAN SPLIT
 *
 * The reference puts the chorus before the volume stage, and applies that stage
 * to the stereo pair. The chorus is NOT linear on its wet path (fast_tanh lives
 * there), so the two orders differ by ~3.6% rms -- measured, not guessed. The
 * chorus therefore has to stay upstream of the output stage, i.e. inside the
 * strip, and it also has to see the un-panned pair: feeding it a panned pair
 * attenuates the dry path by the pan law. Hence: chorus on the mono signal,
 * pan on the result, volume stage last. That is the reference's order exactly,
 * which is why one strip at pan 0 reproduces the JS goldens bit for bit.
 *
 * PAN LAW
 *
 *   angle = (pan + 1) * PI / 4            0 .. PI/2
 *   gainL = cos(angle) * SQRT2
 *   gainR = sin(angle) * SQRT2
 *
 * Equal power. The SQRT2 is a make-up gain so that centre is unity per side
 * rather than -3 dB: without it a mono source would arrive at the bus 3 dB
 * quiet for no musical reason. Sum of the squares is exactly 1 at centre.
 * Centre is stored as 1. A float cosine of pi/4 times sqrt(2) is a hair
 * under 1, which would miss an exact pass-through.
 *
 * Pan always places the strip. Chorus off leaves an identical pair, and that
 * pair is the mono source the knob moves: hard left is the whole voice on the
 * left and silence on the right. Chorus on pans a pair that is already
 * decorrelated. Centre is unity per side, so a chorus-off strip at pan 0 is
 * still an exact pass-through.
 */
#ifndef MIXER_H
#define MIXER_H

#include "juno.h"
#include "juno_fx.h"
#include "juno_state.h"   /* the field tables: append-only, one patch + one master */

#ifdef __cplusplus
extern "C" {
#endif

#define MIX_MAX_STRIPS 2

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L
#define MIX_ISFINITE(x) isfinite(x)
#else
#define MIX_ISFINITE(x) (!((x) != (x)))
#endif

#ifndef MIX_PI
#define MIX_PI      3.14159265358979323846f
#define MIX_SQRT2   1.41421356237309504880f
#endif

typedef struct {
  int   enabled;
  float level;        /* 0..1 linear */
  float pan;          /* -1 hard left, 0 centre, +1 hard right */
  int   midiChannel;  /* 1..16 */

  JunoEngine engine;  /* the mono core */
  JunoChorus chorus;  /* this strip's, because it is what makes the second track */

  /*  Delay is a mono insert on the engine's buffer, before the chorus. One
   *  line: the old second line was the ping-pong, and a mono voice has nothing
   *  to bounce into. The pan then places the dry signal and the echoes together.
   *
   *  Reverb stays after the pan. The dry mix keeps the chorused pair. The tank
   *  is fed the voice from before the chorus, at the same level and pan, so a
   *  chorus sweep is not inside the loop. Delay still feeds it. */
  JunoDelay  delay;
  float roomSend;        /* smoothed amount, not patch state */

  /*  P2.7 clear-once flags. A strip whose delay is bypassed, or which is
   *  disabled, stops running those effects; without these it would keep the
   *  last note in their buffers and replay it on re-enable. Each flag records
   *  that the buffer has already been emptied for the current idle period, so
   *  the clear happens on a transition and never per block. */
  int delayIdle;          /* delay line emptied while its mix is 0 */
  int fxIdle;             /* delay and chorus emptied while the strip is off */

  float *mono;            /* the mono core, >= block size */
  float *tmpL, *tmpR;     /* chorus output pair, >= block size */
  float *stageL, *stageR; /* panned output, >= block size */
} MixStrip;

/*  The master bus: saturation -> stereo-linked compressor -> limiter.
 *
 *  The order is not a preference. Saturate first so the compressor reacts to the
 *  glued signal rather than to the raw sum's transients; limit last so nothing
 *  downstream can exceed the ceiling.
 *
 *  Every stage is bypassed by default. The strip already applies the Juno's own
 *  tanh output stage, and tanh(tanh(x)) is a different sound, so a master that
 *  always saturates could not reproduce the reference and the goldens would
 *  move. These are stages the user engages.
 *
 *  The compressor is STEREO-LINKED: one detector, one gain, both channels. An
 *  unlinked compressor moves the stereo image whenever one side is loud, which
 *  on a master bus is a defect rather than a taste.
 *
 *  Units are all linear amplitude and seconds:
 *    threshold  0.001..1     the level above which gain reduction starts
 *    ratio      1..inf       4 = 4:1, 20+ behaves as a limiter
 *    attack     seconds      how fast gain reduction arrives (~10 ms typical)
 *    release    seconds      how fast it recovers (~100-300 ms typical)
 *    makeup     linear       gain applied after compression
 *    knee       dB, 0 = hard knee
 *  0 in attack or release is read as "instant", and is legitimate: a detector
 *  with instant attack is a peak limiter and that is what a fast ceiling wants.
 */
/*  The tape / transformer stage.
 *
 *  WHY THIS IS NOT A PARAMETER IN juno_params.h
 *
 *  The parameter table is the patch: it is mirrored into the JS reference and the
 *  goldens are rendered from it, so everything in it must be reproducible by the
 *  oracle. The reference has no master bus at all -- its output stage lives inside
 *  Engine -- so a tape curve could never be checked against anything. Master
 *  controls (ceiling, compressor) already live in MixMaster for exactly this
 *  reason, and this joins them. It is tested by tools/mixer_test.c the way the
 *  compressor is: properties, not an oracle.
 *
 *  WHY THE ORDER IS tape -> compressor -> limiter
 *
 *  The tape is first because it is the medium the mix is recorded to: the
 *  compressor should react to the glued, saturated signal rather than to raw
 *  transients. The stage is bypassed by default.
 *
 *  WHAT IT IS
 *
 *  Not a distortion pedal. Three things happen, in the order a tape machine does
 *  them, and each is scaled by `amt` so amt 0 is an exact bypass:
 *
 *    1. head bump   a low shelf around 70 Hz -- the wavelength resonance of the
 *                    record/play head gap, and the reason tape sounds "fat"
 *    2. emphasis     a partial HF boost into the saturator, as recording does
 *    3. saturation   an ASYMMETRIC tanh (a bias term, i.e. the tape bias/record
 *                    head rest offset). Asymmetry is the whole point: a symmetric
 *                    tanh is odd, so it makes third harmonic and no second, which
 *                    is the sound of a fuzz box. Even harmonics are what the ear
 *                    reads as warm, and they need asymmetry to exist.
 *
 *  ...and then de-emphasis (the exact inverse of 2) and a DC blocker, because
 *  asymmetry always costs a DC offset and DC in a bus is a speaker excursion.
 *
 *  A cross-channel term is deliberately NOT included. An earlier draft fed each
 *  channel a fraction of the other's saturated output, which intermodulates the
 *  two (the "glue") but is a feedback path with a gain that can exceed one; the
 *  measurement showed +9 dB of low end and a stage that was no longer unity. The
 *  glue comes from the shared, stereo-persistent state and the head bump instead.
 */
typedef struct {
  float amt, amtTarget;   /* 0..1, ramped so a control move cannot click */
  float tone;             /* 0..1: head bump vs top-end softening          */
  float bumpL, bumpR;     /* head bump one-pole state                      */
  float preL,  preR;      /* record emphasis                               */
  float deL,   deR;       /* play emphasis                                 */
  float dcL,   dcR;       /* dc blocker                                    */
} MixTape;

/*  The transport: wow and flutter for the WHOLE device.
 *
 *  WHY ONE SERVO AND NOT PER-VOICE DRIFT
 *
 *  A tape machine has one capstan. Everything printed through it moves
 *  together, so the intervals inside a chord do not move -- the whole chord
 *  swings, which the ear reads as fullness rather than as mistuning. Drift
 *  applied per voice is the obvious implementation and the wrong one: it moves
 *  each note independently, so unison and polyphony go out of tune. That is a
 *  defect, not a character. This sits after the mix, on the master bus, so
 *  every strip follows one servo by construction.
 *
 *  WHAT IT IS
 *
 *  A fractional delay whose read position is walked by two sines at
 *  non-harmonically-related rates: wow (the reel, ~0.55 Hz) and flutter (the
 *  capstan, ~11.3 Hz). Their sum is a peak pitch deviation of `depth`, which is
 *  the same quantity a tape machine's spec quotes as a percentage: 0.0015 is
 *  2.6 cents and standard for a well-kept machine, 0.005 (8.6 cents) is a worn
 *  one, and above ~0.01 it stops being musical.
 *
 *  The excursion in SAMPLES for one sinusoidal component of depth d at rate f is
 *      A = d * sr / (2 * pi * f)
 *  so at 44.1 kHz depth 0.002 gives 25.5 samples at 0.55 Hz and 1.24 at 11.3 Hz.
 *  MIX_DRIFT_LEN holds the sum with margin at the top of the intended band.
 *
 *  Depth 0 returns immediately and leaves the buffer untouched -- the same
 *  contract as the tape stage -- so the stage costs nothing when unwanted and
 *  the bypass stays bit-exact for the goldens and the headroom test.
 *
 *  The sines are evaluated PER SAMPLE on purpose. Advancing the delay in equal
 *  steps per block is the mistake mixer.c already documents for the tape ramp:
 *  it makes the effect depend on how the host chops time up, so the same music
 *  renders differently at a different block size.
 */
#define MIX_DRIFT_LEN 128      /* power of two; >= 2 * peak excursion */
/*  The two servo rates. 0.55 Hz is a reel turning; 11.3 Hz is the capstan motor
 *  and its pulley, and 11.3 is deliberately not a multiple of 0.55: a 1:20 or
 *  1:24 ratio would make the combined wander repeat every few seconds, which is
 *  audible as a throb rather than as drift. Coprime-ish rates never line up.
 *  In the header because the app draws small variations on them per boot. */
#define MIX_WOW_HZ      0.55f
#define MIX_FLUTTER_HZ 11.3f
typedef struct {
  float *bufL, *bufR;      /* the line, allocated once by mixer_init       */
  int    len, pos;         /* power-of-two length, write cursor            */
  float  depth;            /* 0 = bypassed exactly; 0.001..0.004 typical   */
  float  wowHz, flutterHz; /* the two servo rates                          */
  float  wowPhase, flutterPhase;
  int    primed;           /* the line has been filled from real signal     */
} MixDrift;

typedef struct {
  float ceiling;        /* hard limit, linear (0.95 = the 106's own) */

  MixTape tape;         /* amt 0 = BYPASSED, bit-exact */

  MixDrift drift;       /* depth 0 = BYPASSED, bit-exact */

  /*  Output trim: how hot the bus leaves, applied AFTER the ceiling.
   *
   *  This is the control the bus was missing entirely until it was measured.
   *  There is no other master gain anywhere in the engine -- the only levels
   *  are the per-strip `volume` (a squared curve) and `level` -- so a single
   *  voice at high-pass 0.10, cutoff 0.42 and resonance 0.22 arrived at -19.6 dBFS and the instrument was
   *  quiet no matter how far the user pushed anything. Bypassed at 1.0 (exact),
   *  and a gain that would exceed full scale is hard-clamped rather than
   *  wrapped.                                                                 */
  float outGain;

  /* One global room. The four panel values are normalized, not per patch. */
  float revDecay, revDamp, revLowCut, revReturn;

  /* compressor controls */
  float compThreshold;  /* linear, 0..1  */
  float compRatio;      /* 1..20        */
  float compAttack;     /* seconds      */
  float compRelease;    /* seconds      */
  float compMakeup;     /* linear       */
  float compKnee;       /* dB, 0 = hard knee */
  int   compOn;         /* 0 = bypassed */

  /* detector coefficients, derived once from sr and the times above */
  float atkCoef, relCoef;

  /* state */
  float env;            /* ONE detector: env = max(|L|,|R|) -- stereo-linked */
  float gain;           /* ONE gain, applied to both channels, linear        */
  int   primed;         /* env/gain hold a valid value                        */
} MixMaster;

typedef struct {
  float sr;
  int    nstrips;
  int    maxBlock;

  /*  Exactly nstrips, heap-allocated. Two strips is the whole instrument. */
  MixStrip *strips;
  MixMaster master;
  JunoReverb busReverb; /* one tank for both strips */
  int roomTail;          /* remaining zero-input processing, in samples */

  float *busL, *busR;   /* dry bypass, then the final pre-master sum */
  float *sendL, *sendR; /* independent post-level sends, before chorus sweep */
} Mixer;

int  mixer_init(Mixer *m, float sr, int nstrips, int maxBlock);
/*  delay_max_s <= 0 keeps the 2 s line. stream is ignored. reverb == 0 leaves
 *  the shared tank unallocated. reverb != 0 allocates that one tank. */
int  mixer_init_budget(Mixer *m, float sr, int nstrips, int maxBlock,
                       float delay_max_s, int stream, int reverb);
void mixer_free(Mixer *m);
/*  Bytes calloc'd for this mixer. Zero before a successful init. */
size_t mixer_heap_bytes(const Mixer *m);
void mixer_panic(Mixer *m);

/*  Render one strip into the pair it contributes to the bus.
 *
 *  THIS APPLIES THE PAN AND DOES NOT APPLY `level`. The caller owns the level
 *  (it is a mix decision, and mixer_render owns the mix); the pan belongs here
 *  because it is the end of the strip's own chain -- delay, chorus, pan, then the
 *  output stage. A caller that pans again on the way
 *  to the bus gets a squared pan law and, at centre, no visible symptom.
 *
 *  There is deliberately no mono variant. A strip is a source (mono) plus a
 *  chorus that creates a pair plus a pan that splits it; "the strip's mono
 *  output" would be ambiguous at three different points in that chain, and an
 *  earlier draft of this header had a `monoOut` that the callee zeroed at the
 *  end of the stereo path -- a parameter that looked like an output and was a
 *  trap. Callers add the pair to the bus; tests read the pair.              */
int  mix_strip_render(MixStrip *s, float *outL, float *outR, int n);

/*  Clears the chorus buckets AND its filter/mix state. Clearing only the
 *  buffers leaves a ~50 ms residual out of the BBD one-pole; that was one of
 *  the two M1 bugs. */
void mix_strip_panic(MixStrip *s);

/*  Equal-power pan gains for `pan`. The strip is placed whether or not the
 *  chorus has made a stereo pair. `gR` is exactly 0.0f at pan = -1 (and `gL`
 *  at pan = +1). `width` is kept so existing callers still compile; it does
 *  not turn the pan off. */
void mix_pan_gains(float pan, int width, float *gL, float *gR);

/*  Derive the detector coefficients from sr and the times in `mm`. Call after
 *  changing attack/release (or from mixer_init). Allocates nothing. */
void mix_master_set_times(MixMaster *mm, float sr);

/*  Set the tape stage. `amount` 0..1 (0 = bypassed, exactly), `tone` 0..1 where 0
 *  is head-bump-heavy and 1 is softer on top. Ramps internally; allocates
 *  nothing. Call from any thread except the audio thread mid-block. */
void mix_master_set_tape(MixMaster *mm, float amount, float tone);

/*  Set the transport. `depth` is the peak pitch deviation as a fraction
 *  (0.0015 = 2.6 cents); `wowHz` and `flutterHz` are the two servo rates.
 *  depth 0 bypasses exactly. Allocates nothing; the line is sized by
 *  mixer_init. Call from any thread except the audio thread mid-block. */
void mix_master_set_drift(MixMaster *mm, float depth, float wowHz,
                          float flutterHz, float sr);

/*  Compressor gain, in dB, that the current controls would apply to a signal at
 *  `peak` (linear). Exposed so tests and UIs can ask the same question the DSP
 *  answers, instead of a second copy of the knee maths drifting out of step. */
float mix_master_gr_db(const MixMaster *mm, float peak);

/* --- savable state -------------------------------------------------------- */
/*  Get/set by FIELD INDEX from juno_state.h. These are the library half of the
 *  ABI's juno_abi_{set,get}_{patch,master}_field: a host that links the engine
 *  directly (tools/mixer_test.c, the device app) uses these and never the ABI.
 *
 *  Every setter CLAMPS, so what is stored is always a legal value and
 *  set(x); get() round-trips. A setter that accepted 1e9 for the cutoff would
 *  hand the ladder a coefficient it has no guard for.
 *
 *  Per sound. Ids JUNO_PATCH_*; SOUND and ROOT_NOTE are the two that concern a
 *  sample source and live in juno_abi.c, so they are ignored here.            */
void  mix_strip_set_mix(MixStrip *s, int f, float v);
float mix_strip_get_mix(const MixStrip *s, int f);

/*  Global, ONE instance. Ids JUNO_MASTER_*. `sr` is needed because the
 *  compressor's detector coefficients are derived from it: a recall that
 *  changed the attack time without them would keep the PREVIOUS patch's
 *  response, which is audible and invisible in any check that only compares
 *  stored values.                                                             */
void  mix_master_set(MixMaster *mm, int f, float v, float sr);
float mix_master_get(const MixMaster *mm, int f);

void mixer_note_on(Mixer *m, int channel, int note, float vel);
void mixer_note_off(Mixer *m, int channel, int note);
void mixer_set_strip_param(Mixer *m, int strip, int id, float v);
float mixer_get_strip_param(const Mixer *m, int strip, int id);

/*  Run only the master chain: saturation -> compressor -> limiter, in place.
 *  Exposed because a host with its own bus needs it, and because a compressor
 *  that cannot be fed a known signal cannot be tested. `n` may be any length. */
void mix_master_process(MixMaster *mm, float *L, float *R, int n, float sr);

/*  Level at the master output, in dB, for a given outGain. Exposed so a UI shows
 *  dB rather than a multiplier, and so the default can be asserted by the
 *  thing it is supposed to achieve rather than by its literal value. */
float mix_master_trim_db(float outGain);

/*  Render `n` frames of the whole mixer. This is the only function that writes
 *  what the device hears. `n` must be <= maxBlock, or JUNO_ERR. */
int  mixer_render(Mixer *m, float *outL, float *outR, int n);

#ifdef __cplusplus
}
#endif

#endif /* MIXER_H */
