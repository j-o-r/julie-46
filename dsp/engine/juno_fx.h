/* juno_fx.h — the two time-based effects: a mono delay and a reverb tank.
 *
 * Both were ported from Delay and Reverb in the JS engine this project grew out of
 * (since removed; see src/VENDORED.md). They are no longer the same shape.
 * The delay is one line on the strip's mono signal, before the chorus: the pan
 * places the voice and its echoes together. The reverb is still stereo. It takes
 * the panned pair and returns a pair, which is why it cannot move in front of
 * the pan the way the delay did. The FM-1 has one delay per strip and a
 * single stereo tank on the summed bus.
 *
 * Allocation happens in *_init, once. Neither process() allocates, locks or
 * does I/O.
 *
 * THE WRITE-POINTER CONVENTION, again, because it has now been got wrong three
 * times in this family of code: the delay's and the tank's write pointers are
 * LOCALS inside process(), advanced per sample, and published back at the end
 * of the block. Reading the pointer from the struct inside the sample loop
 * returns one position for the whole block, and the effect becomes a
 * zero-order hold at the block rate -- a 375 Hz buzz at 128-sample blocks.
 */
#ifndef JUNO_FX_H
#define JUNO_FX_H

#include <stdint.h>
#include "juno.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --- mono delay ----------------------------------------------------------- */

#define JUNO_DELAY_MAX_S 2.0f

/* The editor and mixer share one exponential time curve. A short line
 * uses its full travel; the generic long line still tops out at 1.6 s. */
static inline float juno_delay_seconds(float value, float maxTime) {
  float hi = maxTime < 1.6f ? maxTime : 1.6f;
  if (value <= 0.0f) return 0.03f;
  if (value >= 1.0f) return hi;
  return juno_expmap(value, 0.03f, hi);
}

typedef struct {
  float  sr;
  int     size;              /* buffer length in samples, ceil(sr*max)+8 */
  float  *buf;
  int     w;
  juno_s  lp;                /* damping state */
  juno_s  timeOffset;        /* smoothed time minus target, seconds */
  juno_s  targetTime;
  float  maxTime;           /* clamp ceiling; 1.9 s on the default 2 s line */
  juno_s  mix, mixTarget;
  juno_s  fb;                /* feedback 0..0.95 */
  juno_s  dampCoef;
  int     primed;
} JunoDelay;

int  juno_delay_init(JunoDelay *d, float sr);
/*  max_s <= 0 selects JUNO_DELAY_MAX_S. A shorter line is the same delay with
 *  a lower ceiling, so a 2 s init and a short init at mix 0 render the same
 *  samples. The ceiling stays at 1.9 s when the line is the full 2 s. */
int  juno_delay_init_max(JunoDelay *d, float sr, float max_s);
void juno_delay_free(JunoDelay *d);
void juno_delay_set_time(JunoDelay *d, float seconds);
void juno_delay_set_mix(JunoDelay *d, float mix);
void juno_delay_set_feedback(JunoDelay *d, float fb);
void juno_delay_set_tone(JunoDelay *d, float dampHz);
/*  `in` and `out` may be the same buffer. Each sample is read before it is
 *  written, and the delay line is a separate buffer. */
void juno_delay_process(JunoDelay *d, const float *in, float *out, int n);
void juno_delay_reset(JunoDelay *d);

/* --- reverb tank ---------------------------------------------------------- */

#define JUNO_RV_LINES 8
#define JUNO_RV_AP    3

static inline float juno_reverb_seconds(float decay) {
  return juno_expmap(decay, 0.30f, 4.00f);
}

static inline float juno_reverb_low_cut_hz(float lowCut) {
  return juno_expmap(lowCut, 20.0f, 500.0f);
}

typedef struct {
  float *buf;
  int    size;
  int    w;
  juno_s g;
} JunoAllpass;

typedef struct {
  float  sr;
  int     n;
  float  *buf[JUNO_RV_LINES];
  int     len[JUNO_RV_LINES];
  int     w[JUNO_RV_LINES];
  juno_s  damp[JUNO_RV_LINES];
  float mod[JUNO_RV_LINES], step[JUNO_RV_LINES]; /* phase -1..1, signed step */
  float depth; /* peak excursion from the nominal delay in samples */

  JunoAllpass apL[JUNO_RV_AP], apR[JUNO_RV_AP];

  juno_s  fb;
  float  decay, t60;
  float  *preL, *preR;
  int     preLenL, preLenR, preTapL, preTapR, preWL, preWR;
  juno_s  hpL, hpR;
  float dampCoef, hpCoef, returnGain;   /* targets */
  float dampNow, hpNow, returnNow, fbNow; /* per-sample ramps */
  float dampIn, cutIn;                 /* last tone knobs, so a still block skips exp */
  int     toneSet;
  int     primed;
  /* Device tank runs at half rate: these hold one downsampled block. */
  float  *halfInL, *halfInR, *halfOutL, *halfOutR, *halfSendL, *halfSendR;
  int     halfCap;
} JunoReverb;

int  juno_reverb_init(JunoReverb *r, float sr);
void juno_reverb_free(JunoReverb *r);
/* Only when silent: start at the current settings instead of ramping. */
void juno_reverb_latch(JunoReverb *r);
/* Normalized master controls. Higher damping darkens the room. */
void juno_reverb_set_tone(JunoReverb *r, float damp, float lowCut);
void juno_reverb_set_return(JunoReverb *r, float gain);
float juno_reverb_set_decay(JunoReverb *r, float d);
/* `in` is the already weighted direct component of the room path.
 * `send` is the independently weighted sum exciting the tank. The
 * return level affects only reflections, never the direct component. */
void juno_reverb_process(JunoReverb *r, const float *inL, const float *inR,
                         float *outL, float *outR, int n,
                         const float *sendL, const float *sendR);
/*  Clears every buffer that carries sound, the diffusion allpasses included --
 *  those are the ones that get missed, and a stale allpass rings after a panic. */
void juno_reverb_reset(JunoReverb *r);

#ifdef __cplusplus
}
#endif

#endif /* JUNO_FX_H */
