/* juno_fx.c — mono delay and reverb tank. Ports of Delay and Reverb in
 * the original JS engine, since removed (see src/VENDORED.md). See juno_fx.h for the
 * write-pointer convention. The delay is no longer the stereo ping-pong that
 * port started as: one line, on the mono voice. The reverb is still a stereo tank.
 *
 * Audio and coefficients are float. The per-sample state is juno_s.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "juno_fx.h"
#ifdef JULIE46_DEVICE
#include "plat.h"   /* PLAT_FAR: the sample loop is in RAM, out of a direct call's reach */
#endif

/* --- mono delay ----------------------------------------------------------- */

static float clampd(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }

int juno_delay_init_max(JunoDelay *d, float sr, float max_s) {
  memset(d, 0, sizeof(*d));
  if (!(max_s > 0.0f)) max_s = JUNO_DELAY_MAX_S;
  if (max_s < 0.05f) max_s = 0.05f;
  if (max_s > JUNO_DELAY_MAX_S) max_s = JUNO_DELAY_MAX_S;
  d->sr = sr;
  d->size = (int)juno_ceilf(sr * max_s) + 8;
  d->buf = (float *)calloc((size_t)d->size, sizeof(float));
  if (!d->buf) { juno_delay_free(d); return JUNO_ERR; }
  /*  1.9 s on a 2 s line is the historical ceiling. A shorter line uses its
   *  own length: the read clamp already stops size-4 samples short of the end. */
  d->maxTime = max_s >= JUNO_DELAY_MAX_S ? 1.9f : max_s;
  d->targetTime = (juno_s)(d->maxTime < 0.3f ? d->maxTime : 0.3f);
  d->mix = JUNO_SC(0.0f); d->mixTarget = JUNO_SC(0.0f);
  d->fb = JUNO_SC(0.35f);
  juno_delay_set_tone(d, 3500.0f);
  d->primed = 1;
  return JUNO_OK;
}

int juno_delay_init(JunoDelay *d, float sr) {
  return juno_delay_init_max(d, sr, JUNO_DELAY_MAX_S);
}

void juno_delay_free(JunoDelay *d) {
  free(d->buf); d->buf = NULL;
  d->primed = 0;
}

void juno_delay_set_time(JunoDelay *d, float seconds) {
  float hi = d->maxTime >= 0.02f ? d->maxTime : 1.9f;
  float next = clampd(seconds, 0.02f, hi);
  /* Keep the current tap continuous. Repeated writes of the same target
   * must not round the remaining distance at every block boundary. */
  if (next != d->targetTime) {
    d->timeOffset = (d->targetTime + d->timeOffset) - next;
    d->targetTime = next;
  }
}
void juno_delay_set_mix(JunoDelay *d, float mix)     { d->mixTarget = (juno_s)clampd(mix, 0.0f, 1.0f); }
void juno_delay_set_feedback(JunoDelay *d, float fb) { d->fb = (juno_s)clampd(fb, 0.0f, 0.95f); }
void juno_delay_set_tone(JunoDelay *d, float dampHz) {
  d->dampCoef = (juno_s)clampd(1.0f - fm_expf(-JUNO_TAU * dampHz / d->sr), 0.02f, 1.0f);
}

void juno_delay_reset(JunoDelay *d) {
  if (d->buf) memset(d->buf, 0, (size_t)d->size * sizeof(float));
  d->w = 0; d->lp = JUNO_SC(0.0f);
  d->mix = JUNO_SC(0.0f); d->timeOffset = 0.0f;
}

#ifdef JULIE46_DEVICE
#define DL_INLINE __attribute__((always_inline)) static inline
#else
#define DL_INLINE static inline
#endif

/*  `w` is passed in, never read from the struct: see juno_fx.h. */
DL_INLINE juno_s delay_read(const float *buf, int size, juno_s delaySamples, int w) {
  juno_s pos = (juno_s)w - delaySamples;
  int i0;
  juno_s f, a, b;
  while (pos < JUNO_SC(0.0f)) pos += (juno_s)size;
  i0 = (int)pos;
  f  = pos - (juno_s)i0;
  a  = (juno_s)buf[i0 % size];
  b  = (juno_s)buf[(i0 + 1) % size];
  return a + f * (b - a);
}

DL_INLINE juno_s clamp_s(juno_s x, juno_s a, juno_s b) {
  return x < a ? a : (x > b ? b : x);
}

/*  The delay sample loop runs from RAM on the device. From flash it missed
 *  the 2.90 ms block once eight voices and the repeats were sounding. */
#ifdef JULIE46_DEVICE
__attribute__((section(".app_ram")))
#endif
static void delay_run(JunoDelay *d, const float *in, float *out, int n,
                      juno_s glide, juno_s mixRate) {
  const float sr   = d->sr;
  const juno_s srS = (juno_s)sr;
  const juno_s size = (juno_s)d->size;
  const juno_s fb = d->fb, dc = d->dampCoef;
  /* Smooth the remaining distance, not the absolute time. At 500 ms
   * adding a tiny step to absolute time stalls a sample short. */
  const juno_s target = d->targetTime;
  juno_s remaining = d->timeOffset;
  juno_s mix = d->mix, lp = d->lp;
  float *buf = d->buf;
  int w = d->w;
  int i;

  for (i = 0; i < n; i++) {
    juno_s ds, r, echo, inV;

    remaining -= remaining * glide;
    ds = clamp_s((target + remaining) * srS, JUNO_SC(1.0f), size - JUNO_SC(4.0f));
    r = delay_read(buf, d->size, ds, w);

    /* damping on the way round: each repeat is darker than the last */
    lp += dc * (r - lp);
    echo = lp;

    inV = (juno_s)in[i];
    buf[w] = (float)(inV + echo * fb);

    w++; if (w >= d->size) w = 0;
    mix += (d->mixTarget - mix) * mixRate;

    /*  Dry plus the echo. At mix 0 this is the input, sample for sample, so a
     *  tail that has finished fading is a bypass. */
    out[i] = (float)(inV + echo * mix);
  }

  d->w = w;
  /* Sub-nanosecond offsets are below float resolution even at 20 ms. */
  d->timeOffset = (remaining < 0.0f ? -remaining : remaining) < 1e-10f ? 0.0f : remaining;
  d->mix = mix; d->lp = lp;
}

void juno_delay_process(JunoDelay *d, const float *in, float *out, int n) {
  const float sr   = d->sr;
  const juno_s glide = (juno_s)(1.0f - fm_expf(-1.0f / (0.04f * sr)));   /* ~40 ms time glide  */
  const juno_s mixRate = (juno_s)(1.0f - fm_expf(-1.0f / (0.02f * sr))); /* 20 ms mix fade     */
#ifdef JULIE46_DEVICE
  PLAT_FAR(delay_run)(d, in, out, n, glide, mixRate);
#else
  delay_run(d, in, out, n, glide, mixRate);
#endif
}

/* --- reverb --------------------------------------------------------------- */

/* Nominal lengths at 48 kHz, before adding space for the moving reads.
 * Three diffusers per input feed eight shared feedback lines. */
static const int RV_LEN[JUNO_RV_LINES] = { 1119, 1260, 1388, 1549, 1674, 1805, 1976, 2140 };
static const int RV_AP[JUNO_RV_AP]     = { 113, 173, 263 };

static int allpass_init(JunoAllpass *a, int samples, float g) {
  if (samples < 1) samples = 1;
  a->size = samples;
  a->buf = (float *)calloc((size_t)samples, sizeof(float));
  a->w = 0;
  a->g = (juno_s)g;
  return a->buf ? 1 : 0;
}

/*  The sample loop runs from RAM on the device (section .app_ram). Fetched
 *  from flash, with the USB record path using the same cache, it was missing
 *  the block: the record ring repeated the last sample, and that click rang
 *  in the shortest line. These helpers stay inside that one function. */
#ifdef JULIE46_DEVICE
#define RV_HOT __attribute__((always_inline)) static inline
#else
#define RV_HOT static
#endif

/*  y[n] = -g*x[n] + x[n-D] + g*y[n-D]  -- flat magnitude, dense phase */
RV_HOT juno_s allpass_tick(JunoAllpass *a, juno_s x) {
  juno_s r = (juno_s)a->buf[a->w];
  juno_s y = -a->g * x + r;
  a->buf[a->w] = (float)(x + a->g * y);
  if (++a->w >= a->size) a->w = 0;
  return y;
}

void juno_reverb_latch(JunoReverb *r) {
  r->fbNow = r->fb;
  r->dampNow = r->dampCoef;
  r->hpNow = r->hpCoef;
  r->returnNow = r->returnGain;
}

/* Different starting phases and rates avoid a synchronized pitch sweep.
 * A triangle travels four phase units per cycle. The parabolic read curve
 * below flattens both turnarounds. Resetting a room is deterministic. */
static void reverb_mod_init(JunoReverb *r) {
  static const float hz[JUNO_RV_LINES] = {
    0.3751f, 0.5687f, 0.7139f, 0.4477f, 0.6413f, 0.4961f, 0.3509f, 0.8107f
  };
  r->depth = r->sr * 0.000415f;
  for (int i = 0; i < r->n; ++i) {
    r->mod[i] = (float)((i * 7 + 3) % 17) * 0.125f - 1.0f;
    r->step[i] = ((i & 1) ? -4.0f : 4.0f) * hz[i] / r->sr;
  }
}

int juno_reverb_init(JunoReverb *r, float sr) {
#ifdef JULIE46_DEVICE
  /* Half-rate tank: eight voices plus the room sat on the 2.90 ms block. */
  const float tankSr = sr * 0.5f;
#else
  const float tankSr = sr;
#endif
  const float scale = tankSr / 48000.0f;
  int i;

  memset(r, 0, sizeof(*r));
  r->sr = tankSr;
  r->n = JUNO_RV_LINES;
  reverb_mod_init(r);
  for (i = 0; i < r->n; i++) {
    /* Read ahead of the oldest sample by 2..2+2*depth. One extra
     * excursion plus two guard samples keeps the nominal delay centred. */
    int len = (int)juno_lroundf((float)RV_LEN[i] * scale);
    if (len < 2) len = 2;
    len += (int)juno_ceilf(r->depth) + 2;
    r->len[i] = len;
    r->buf[i] = (float *)calloc((size_t)len, sizeof(float));
    if (!r->buf[i]) { juno_reverb_free(r); return JUNO_ERR; }
  }

  for (i = 0; i < JUNO_RV_AP; i++) {
    int sizeL = (int)juno_lroundf((float)RV_AP[i] * scale);
    int sizeR = (int)juno_lroundf((float)RV_AP[i] * 1.31f * scale) + 1;
    float g = 0.62f - (float)i * 0.06f;
    if (!allpass_init(&r->apL[i], sizeL, g) ||
        !allpass_init(&r->apR[i], sizeR, g)) {
      juno_reverb_free(r);
      return JUNO_ERR;
    }
  }

  /* Predelay is consumed inside reverb_run, which on the device ticks at
   * tankSr. Using the audio rate here would double the 5 ms / 7 ms taps. */
  r->preTapL = (int)juno_lroundf(tankSr * 0.005f);
  r->preTapR = (int)juno_lroundf(tankSr * 0.007f);
  if (r->preTapL < 1) r->preTapL = 1;
  if (r->preTapR < 1) r->preTapR = 1;
  r->preLenL = r->preTapL + 4;
  r->preLenR = r->preTapR + 4;
  r->preL = (float *)calloc((size_t)r->preLenL, sizeof(float));
  r->preR = (float *)calloc((size_t)r->preLenR, sizeof(float));
  if (!r->preL || !r->preR) { juno_reverb_free(r); return JUNO_ERR; }

#ifdef JULIE46_DEVICE
  r->halfCap = 128;
  r->halfInL = (float *)calloc((size_t)r->halfCap, sizeof(float));
  r->halfInR = (float *)calloc((size_t)r->halfCap, sizeof(float));
  r->halfOutL = (float *)calloc((size_t)r->halfCap, sizeof(float));
  r->halfOutR = (float *)calloc((size_t)r->halfCap, sizeof(float));
  r->halfSendL = (float *)calloc((size_t)r->halfCap, sizeof(float));
  r->halfSendR = (float *)calloc((size_t)r->halfCap, sizeof(float));
  if (!r->halfInL || !r->halfInR || !r->halfOutL || !r->halfOutR
      || !r->halfSendL || !r->halfSendR) {
    juno_reverb_free(r);
    return JUNO_ERR;
  }
#endif

  juno_reverb_set_decay(r, 0.5f);
  juno_reverb_set_tone(r, 0.5f, 0.5f);
  juno_reverb_set_return(r, 0.75f);
  juno_reverb_latch(r);
  r->primed = 1;
  return JUNO_OK;
}

void juno_reverb_free(JunoReverb *r) {
  int i;
  for (i = 0; i < JUNO_RV_LINES; i++) { free(r->buf[i]); r->buf[i] = NULL; }
  for (i = 0; i < JUNO_RV_AP; i++) {
    free(r->apL[i].buf); r->apL[i].buf = NULL;
    free(r->apR[i].buf); r->apR[i].buf = NULL;
  }
  free(r->preL); r->preL = NULL;
  free(r->preR); r->preR = NULL;
  free(r->halfInL); r->halfInL = NULL;
  free(r->halfInR); r->halfInR = NULL;
  free(r->halfOutL); r->halfOutL = NULL;
  free(r->halfOutR); r->halfOutR = NULL;
  free(r->halfSendL); r->halfSendL = NULL;
  free(r->halfSendR); r->halfSendR = NULL;
  r->halfCap = 0;
  r->primed = 0;
}

void juno_reverb_set_tone(JunoReverb *r, float damp, float lowCut) {
  /* 7200 -> 1800 -> 450 Hz. Midpoint reproduces the original filters. */
  float hz;
  if (r->toneSet && r->dampIn == damp && r->cutIn == lowCut) return;
  r->dampIn = damp;
  r->cutIn = lowCut;
  r->toneSet = 1;
  hz = juno_expmap(damp, 7200.0f, 450.0f);
  r->dampCoef = 1.0f - fm_expf(-JUNO_TAU * hz / r->sr);
  r->hpCoef = 1.0f - fm_expf(-JUNO_TAU * juno_reverb_low_cut_hz(lowCut) / r->sr);
}

void juno_reverb_set_return(JunoReverb *r, float gain) {
  r->returnGain = clampd(gain, 0.0f, 1.0f);
}

float juno_reverb_set_decay(JunoReverb *r, float d) {
  float t60, shortest = 1e30f;
  int i;
  float next = clampd(d, 0.0f, 1.0f);
  if (r->primed && r->decay == next) return r->t60;
  r->decay = next;
  t60 = juno_reverb_seconds(r->decay);
  r->t60 = t60;
  /* Reference the shortest allocated line (including tap headroom).
   * Calibrated at Damp 50 and Low Cut 100 Hz against the stereo decay
   * integral. At 44.1 kHz the 4 s setting uses about 0.953 feedback. */
  for (i = 0; i < r->n; i++) if ((float)r->len[i] < shortest) shortest = (float)r->len[i];
  r->fb = clampd(fm_powf(10.0f, -3.55f * shortest / (t60 * r->sr)), 0.0f, 0.96f);
  return t60;
}

void juno_reverb_reset(JunoReverb *r) {
  int i;
  reverb_mod_init(r);
  for (i = 0; i < r->n; i++) {
    if (r->buf[i]) memset(r->buf[i], 0, (size_t)r->len[i] * sizeof(float));
    r->damp[i] = JUNO_SC(0.0f);
    r->w[i] = 0;
  }
  for (i = 0; i < JUNO_RV_AP; i++) {
    if (r->apL[i].buf) memset(r->apL[i].buf, 0, (size_t)r->apL[i].size * sizeof(float));
    if (r->apR[i].buf) memset(r->apR[i].buf, 0, (size_t)r->apR[i].size * sizeof(float));
    r->apL[i].w = r->apR[i].w = 0;
  }
  if (r->preL) memset(r->preL, 0, (size_t)r->preLenL * sizeof(float));
  if (r->preR) memset(r->preR, 0, (size_t)r->preLenR * sizeof(float));
  r->preWL = r->preWR = 0;
  r->hpL = r->hpR = JUNO_SC(0.0f);
  juno_reverb_latch(r);
}

/* Normalized four-point butterfly used by the eight-line transform. */
RV_HOT void hadamard4(juno_s *a) {
  const juno_s h = JUNO_SC(0.5f);
  juno_s t0 = a[0] + a[1];
  juno_s t1 = a[0] - a[1];
  juno_s t2 = a[2] + a[3];
  juno_s t3 = a[2] - a[3];
  a[0] = (t0 + t2) * h;
  a[1] = (t1 + t3) * h;
  a[2] = (t0 - t2) * h;
  a[3] = (t1 - t3) * h;
}

/* Executed in RAM: no libm, allocations, or calls back into flash. */
RV_HOT float reverb_read(JunoReverb *r, int k, int w) {
  float m = r->mod[k] + r->step[k];
  if (m > 1.0f || m < -1.0f) {
    r->step[k] = -r->step[k];
    m = (m > 0.0f ? 2.0f : -2.0f) - m;
  }
  r->mod[k] = m;
  float tap = r->depth * (1.0f + m * (2.0f - (m < 0 ? -m : m))) + 2.0f;
  int off = (int)tap;
  int a = w + off;
  if (a >= r->len[k]) a -= r->len[k];
  int b = a + 1 == r->len[k] ? 0 : a + 1;
  float v = r->buf[k][a];
  return v + (tap - (float)off) * (r->buf[k][b] - v);
}

/* Room path only. Keep unity slope at the knee and approach
 * 0.76 smoothly (0.95 after the default 1.25x master trim). */
RV_HOT float reverb_bus(float x) {
  const float knee = 0.70f, cap = 0.76f;
  float a = x < 0.0f ? -x : x;
  if (a <= knee) return x;
  float z = (a - knee) / (cap - knee);
  float y = cap - (cap - knee) / (1.0f + z + z*z);
  return x < 0.0f ? -y : y;
}

/* All four targets are computed outside the RAM loop. The shared ramp
 * has a 20 ms time constant, with exact endpoints even in float. */
RV_HOT float room_step(float now, float target, float rate) {
  float next = now + (target - now) * rate;
  return next == now || (target == 0.0f && next < 1e-6f) ? target : next;
}

#ifdef JULIE46_DEVICE
__attribute__((section(".app_ram")))
#endif
static void reverb_run(JunoReverb *r, const float *inL, const float *inR,
                       float *outL, float *outR, int n,
                       float rate,
                       const float *sendL, const float *sendR) {
  float fb = r->fbNow, dampc = r->dampNow, hpCoef = r->hpNow, wet = r->returnNow;
  juno_s hpL = r->hpL, hpR = r->hpR;
  int preWL = r->preWL, preWR = r->preWR;
  int ww[JUNO_RV_LINES];
  int i, k;

  for (k = 0; k < r->n; k++) ww[k] = r->w[k];
  if (!sendL) sendL = inL;
  if (!sendR) sendR = inR;

  for (i = 0; i < n; i++) {
    juno_s dl, dr, xl, xr, y[JUNO_RV_LINES], tL, tR;

    if (fb != r->fb) fb = room_step(fb, r->fb, rate);
    /* Reduce only new input as feedback builds past roughly 2 s. Use
     * the ramped gain so edits don't step or attenuate existing tails. */
    float injK = 0.53f;
    if (fb > 0.90f) injK -= 2.5f * (fb - 0.90f);
    if (dampc != r->dampCoef) dampc = room_step(dampc, r->dampCoef, rate);
    if (hpCoef != r->hpCoef) hpCoef = room_step(hpCoef, r->hpCoef, rate);
    if (wet != r->returnGain) wet = room_step(wet, r->returnGain, rate);

    /* Pre-delay only on the sends. */
    r->preL[preWL] = sendL[i];
    r->preR[preWR] = sendR[i];
    {
      int tap = preWL + (r->preLenL - r->preTapL);
      if (tap >= r->preLenL) tap -= r->preLenL;
      dl = (juno_s)r->preL[tap];
      tap = preWR + (r->preLenR - r->preTapR);
      if (tap >= r->preLenR) tap -= r->preLenR;
      dr = (juno_s)r->preR[tap];
    }
    preWL++; if (preWL >= r->preLenL) preWL = 0;
    preWR++; if (preWR >= r->preLenR) preWR = 0;

    xl = dl; xr = dr;
    for (k = 0; k < JUNO_RV_AP; k++) {
      xl = allpass_tick(&r->apL[k], xl);
      xr = allpass_tick(&r->apR[k], xr);
    }

    /* Interpolate each moving read before damping and feedback. */
    for (k = 0; k < JUNO_RV_LINES; k++) {
      float v = reverb_read(r, k, ww[k]);
      r->damp[k] += dampc * (v - r->damp[k]);
      y[k] = r->damp[k];
    }
    /* Two orthogonal projections, distinct from the injection masks. */
    tL = 0.5f * ((y[0] + y[1]) - (y[2] + y[3]) + (y[4] - y[5]) + (y[6] - y[7]));
    tR = 0.5f * ((y[0] - y[1]) + (y[2] - y[3]) - (y[4] + y[5]) + (y[6] + y[7]));
    /* Normalized 8x8 Hadamard, with rows 0, 2, 6 and 7 negated to
     * vary the sign of repeated reflections without adding loop gain. */
    hadamard4(y);
    hadamard4(y + 4);
    for (k = 0; k < 4; ++k) {
      float a = y[k], b = y[k + 4];
      y[k] = (a + b) * 0.70710678f;
      y[k + 4] = (a - b) * 0.70710678f;
    }
    y[0] = -y[0]; y[2] = -y[2]; y[6] = -y[6]; y[7] = -y[7];

    /* Each input excites four lines with half-amplitude copies. */
    xl *= 0.5f * injK;
    xr *= 0.5f * injK;
    for (k = 0; k < JUNO_RV_LINES; k++) {
      float inj = (k & 1) ? xr : xl;
      if (k == 2 || k == 7) inj = -inj;
      r->buf[k][ww[k]] = y[k] * fb + inj;
      if (++ww[k] >= r->len[k]) ww[k] = 0;
    }

    hpL += hpCoef * (tL - hpL);
    hpR += hpCoef * (tR - hpR);
    tL -= hpL;
    tR -= hpR;

    float left = inL[i] + tL * wet;
    float right = inR[i] + tR * wet;
    outL[i] = reverb_bus(left);
    outR[i] = reverb_bus(right);
  }

  for (k = 0; k < r->n; k++) r->w[k] = ww[k];
  r->preWL = preWL; r->preWR = preWR;
  r->hpL = hpL; r->hpR = hpR;
  r->fbNow = fb; r->dampNow = dampc; r->hpNow = hpCoef; r->returnNow = wet;
}

void juno_reverb_process(JunoReverb *r, const float *inL, const float *inR,
                         float *outL, float *outR, int n,
                         const float *sendL, const float *sendR) {
  float rate = 1.0f - fm_expf(-1.0f / (0.020f * r->sr));
#ifdef JULIE46_DEVICE
  /* 128 audio frames become 64 tank samples. The tank is the remaining
   * cost that put eight voices plus the room over the 2.90 ms block. */
  if (r->halfInL && n >= 2 && (n % 2) == 0 && (n / 2) <= r->halfCap) {
    int i, h = n / 2;
    const float *sL = sendL ? sendL : inL;
    const float *sR = sendR ? sendR : inR;
    for (i = 0; i < h; i++) {
      r->halfInL[i] = 0.5f * (inL[2 * i] + inL[2 * i + 1]);
      r->halfInR[i] = 0.5f * (inR[2 * i] + inR[2 * i + 1]);
      r->halfSendL[i] = 0.5f * (sL[2 * i] + sL[2 * i + 1]);
      r->halfSendR[i] = 0.5f * (sR[2 * i] + sR[2 * i + 1]);
    }
    PLAT_FAR(reverb_run)(r, r->halfInL, r->halfInR, r->halfOutL, r->halfOutR, h,
                         rate, r->halfSendL, r->halfSendR);
    for (i = 0; i < h; i++) {
      float l = r->halfOutL[i], rr = r->halfOutR[i];
      outL[2 * i] = l;
      outR[2 * i] = rr;
      outL[2 * i + 1] = l;
      outR[2 * i + 1] = rr;
    }
    return;
  }
  PLAT_FAR(reverb_run)(r, inL, inR, outL, outR, n, rate, sendL, sendR);
#else
  reverb_run(r, inL, inR, outL, outR, n, rate, sendL, sendR);
#endif
}
