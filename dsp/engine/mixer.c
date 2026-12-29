/* mixer.c — strips, pan and the master bus.
 *
 * See mixer.h for the architecture and for why the chorus sits at the pan
 * split. Anything allocated is allocated here or in juno_engine_init, once;
 * mixer_render() allocates nothing, locks nothing and does no I/O.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "mixer.h"
#ifdef JULIE46_DEVICE
#include "plat.h"
#define MIX_HOT PLAT_RAM_CODE
#else
#define MIX_HOT
#endif

MIX_HOT static void mix_pan_run(const float *inL, const float *inR,
                                float *outL, float *outR, int n, float gL, float gR);
MIX_HOT static void mix_bus_add(float *busL, float *busR,
                                const float *stageL, const float *stageR,
                                int n, float level);
MIX_HOT static float mix_send_run(float *busL, float *busR, float *outL, float *outR,
                                  float *sendL, float *sendR,
                                  const float *stageL, const float *stageR,
                                  const float *mono, int n,
                                  float send, float target, float rate,
                                  float level, float gain, float gL, float gR);
MIX_HOT static void mix_wet_add(float *busL, float *busR,
                                const float *wetL, const float *wetR, int n);
MIX_HOT static void mix_master_run(float *L, float *R, int n,
                                   float ceil_, float outGain);

/* --- pan ------------------------------------------------------------------ */

void mix_pan_gains(float pan, int width, float *gL, float *gR) {
  float a;
  /*  Width used to mean "chorus off, so do not pan". That left a mono voice
   *  in both speakers no matter where the knob sat. Pan places the strip
   *  either way. Centre is unity per side, so chorus off at pan 0 is still
   *  an exact pass-through. */
  (void)width;
  if (pan < -1.0f) pan = -1.0f;
  if (pan >  1.0f) pan =  1.0f;

  /*  Centre is written as 1. float cos(pi/4)*sqrt(2) sits a hair under 1,
   *  and a centre strip has to be an exact pass-through. The ends are
   *  written as silence on the far side for the same reason. */
  if (pan <= -1.0f) { *gL = MIX_SQRT2; *gR = 0.0f; return; }
  if (pan >=  1.0f) { *gL = 0.0f;       *gR = MIX_SQRT2; return; }
  if (pan == 0.0f)  { *gL = 1.0f;       *gR = 1.0f; return; }

  a = (pan + 1.0f) * (MIX_PI / 4.0f);
  *gL = fm_cosf(a) * MIX_SQRT2;
  *gR = fm_sinf(a) * MIX_SQRT2;
}

/* --- one strip ------------------------------------------------------------ */

/*  Empty this strip's own effects without disturbing its settings.
 *
 *  Only the buffers and the read/filter state are cleared: the modes, the mix
 *  targets and the patch values stay, so the strip comes back sounding the way
 *  it was set not the way it was cleared. The shared room is NOT here; it is
 *  one tank for both strips and is drained by mixer_render on its own counter.
 *
 *  This is the "clear once, safely" half of P2.7. It runs on a strip that is
 *  already silent (disabled, or with its delay mix at zero), so it cannot cut
 *  an audible tail, and it does not run per block. */
static void strip_clear_fx(MixStrip *s) {
  juno_delay_reset(&s->delay);
  if (s->chorus.bufA) memset(s->chorus.bufA, 0, (size_t)s->chorus.size * sizeof(float));
  if (s->chorus.bufB) memset(s->chorus.bufB, 0, (size_t)s->chorus.size * sizeof(float));
  s->chorus.w   = 0;
  s->chorus.lpL = JUNO_SC(0.0f);
  s->chorus.lpR = JUNO_SC(0.0f);
}

int mix_strip_render(MixStrip *s, float *outL, float *outR, int n) {
  JunoEngine *e = &s->engine;
  const int width = juno_engine_width(e);
  float gL = 1.0f, gR = 1.0f;
  float vol, g;

  if (!s->enabled) {
    /*  Keep the engine's LFO/lfo-delay state advancing so that enabling a strip
     *  mid-phrase does not change the sound of what comes next. */
    if (juno_engine_render(e, s->mono, n) != JUNO_OK) return JUNO_ERR;
    /*  Empty the delay and chorus ONCE, on the block the strip went off.
     *
     *  They used to be skipped while disabled, which froze them with the last
     *  note still inside; re-enabling played it back. Clearing here cannot cut
     *  an audible tail because a disabled strip's output is discarded, and doing
     *  it once keeps the memset off the per-block path. The engine above keeps
     *  running so its LFO state comes back in step. */
    if (!s->fxIdle) { strip_clear_fx(s); s->fxIdle = 1; }
    if (outL) memset(outL, 0, (size_t)n * sizeof(float));
    if (outR) memset(outR, 0, (size_t)n * sizeof(float));
    return JUNO_OK;
  }
  s->fxIdle = 0;

  if (juno_engine_render(e, s->mono, n) != JUNO_OK) return JUNO_ERR;

  /*  Mono delay, on the engine buffer, before the chorus.
   *
   *  The chorus is what makes a pair and the pan is what places it, so a delay
   *  here stays one line and the echoes sit wherever the voice sits. It has to
   *  be upstream of both: a delay after the pan is already a stereo effect, which
   *  is the ping-pong this replaced.
   *
   *  Off means BYPASSED, and bypassed must be bit-exact -- the goldens are the
   *  reason. An effect that has been used still holds a tail, so its mix ramp
   *  keeps running or switching the delay off chops the echoes. At mix exactly
   *  0 the output is the input, sample for sample. */
  {
    const float dMix = e->params[JUNO_DELAY];
    if (dMix > 0.001f || s->delay.mix > JUNO_SC(1e-4f) || s->delay.mixTarget > JUNO_SC(1e-4f)) {
      juno_delay_set_mix(&s->delay, (float)dMix);
      juno_delay_set_time(&s->delay, juno_delay_seconds(e->params[JUNO_DELAY_TIME],
                                                       s->delay.maxTime));
      juno_delay_set_feedback(&s->delay, (float)e->params[JUNO_DELAY_FB]);
      juno_delay_set_tone(&s->delay, (float)juno_expmap(e->params[JUNO_DELAY_TONE], 400.0f, 12000.0f));
      juno_delay_process(&s->delay, s->mono, s->mono, n);
      s->delayIdle = 0;
    } else if (!s->delayIdle) {
      /*  The mix ramp has finished at zero, so this line is silent and the
       *  branch above will not run again until the delay is turned back on.
       *  Empty it now, once, instead of leaving the old note in it to replay
       *  when it is re-enabled. Nothing audible is lost: the mix is 0. */
      juno_delay_reset(&s->delay);
      s->delayIdle = 1;
    }
  }

  /*  The chorus runs EVERY block, in every mode, including mode 0.
   *
   *  It is tempting to skip it when the mode is off -- a mode-0 chorus is a
   *  bit-exact pass-through, so the output is the same, and it saves the work.
   *  Do not: the chorus carries ramped mix state (mixA/mixB/dryMix) and the BBD
   *  lines, so a mode change is a CROSSFADE. Skipping the off blocks freezes
   *  that state and the next mode change steps instead of ramping. The
   *  chorus-mode-change golden exists for exactly this and it caught it: 5.4e-2,
   *  first divergence at block 25 -- the block the mode went to 0.                */
  juno_chorus_set_mode(&s->chorus, (int)e->params[JUNO_CHORUS]);
  juno_chorus_process(&s->chorus, s->mono, n, s->tmpL, s->tmpR);   /* mono -> pair */

  mix_pan_gains((float)s->pan, width, &gL, &gR);

  /*  Chorus, then level. vol^2 * 1.6 * 0.95 is the small-signal gain the old
   *  tanh stage had. That tanh sat on the sum of the voices, so a second note
   *  bent the first and a chord flat-topped. Each voice already has its own
   *  filter. The strip adds them. */
  vol = e->params[JUNO_VOLUME];
  g   = vol * vol * 1.6f * 0.95f;
  (void)width;
#ifdef JULIE46_DEVICE
  PLAT_FAR(mix_pan_run)(s->tmpL, s->tmpR, outL, outR, n, gL * g, gR * g);
#else
  mix_pan_run(s->tmpL, s->tmpR, outL, outR, n, gL * g, gR * g);
#endif

  return JUNO_OK;
}

MIX_HOT static void mix_pan_run(const float *inL, const float *inR,
                         float *outL, float *outR, int n, float gL, float gR) {
  int i;
  if (outL) {
    for (i = 0; i < n; i++) outL[i] = inL[i] * gL;
  }
  if (outR) {
    for (i = 0; i < n; i++) outR[i] = inR[i] * gR;
  }
}

void mix_strip_panic(MixStrip *s) {
  juno_engine_panic(&s->engine);
  if (s->chorus.bufA) memset(s->chorus.bufA, 0, (size_t)s->chorus.size * sizeof(float));
  if (s->chorus.bufB) memset(s->chorus.bufB, 0, (size_t)s->chorus.size * sizeof(float));
  s->chorus.lpL = JUNO_SC(0.0f);
  s->chorus.lpR = JUNO_SC(0.0f);
  s->chorus.w   = 0;
  /* the mix ramps too: leaving them behind means the next note fades in at the
     old mode's gain rather than the new one */
  s->chorus.mixA   = JUNO_SC(0.0f);
  s->chorus.mixB   = JUNO_SC(0.0f);
  s->chorus.dryMix = JUNO_SC(1.0f);
  s->chorus.phaseA = JUNO_SC(0.0f);
  s->chorus.phaseB = JUNO_SC(0.0f);

  /* The shared tank is cleared separately by mixer_panic. */
  juno_delay_reset(&s->delay);
  s->roomSend = -1.0f; /* latch the next patch on the first block after panic */
}

void mixer_set_strip_param(Mixer *m, int strip, int id, float v) {
  if (strip < 0 || strip >= m->nstrips) return;
  juno_engine_set_param(&m->strips[strip].engine, id, v);
}

float mixer_get_strip_param(const Mixer *m, int strip, int id) {
  if (strip < 0 || strip >= m->nstrips) return 0.0f;
  return juno_engine_get_param(&m->strips[strip].engine, id);
}

/* --- the mixer ------------------------------------------------------------ */

int mixer_init(Mixer *m, float sr, int nstrips, int maxBlock) {
  return mixer_init_budget(m, sr, nstrips, maxBlock, 0.0f, 1, 1);
}

int mixer_init_budget(Mixer *m, float sr, int nstrips, int maxBlock,
                      float delay_max_s, int stream, int reverb) {
  int i;

  (void)stream;
  if (!m) return JUNO_ERR;
  if (nstrips < 1 || nstrips > MIX_MAX_STRIPS) return JUNO_ERR;
  if (maxBlock < 1) return JUNO_ERR;

  memset(m, 0, sizeof(*m));
  m->sr = sr;
  m->nstrips = nstrips;
  m->maxBlock = maxBlock;
  m->strips = (MixStrip *)calloc((size_t)nstrips, sizeof(MixStrip));
  if (!m->strips) return JUNO_ERR;

  m->master.ceiling       = 0.95f;
  /*  +1.9 dB. One open-filter voice lands near -12 dBFS. A six-note chord of
   *  the same voice stays under full scale, so the trim is not what clips a
   *  chord. The ceiling still catches a hotter patch. */
  m->master.outGain       = 1.25f;
  m->master.compOn        = 0;          /* bypassed: the goldens depend on it */
  m->master.compThreshold = 0.30f;      /* -10.5 dBFS */
  m->master.compRatio     = 4.0f;
  m->master.compAttack    = 0.010f;     /* 10 ms  */
  m->master.compRelease   = 0.150f;     /* 150 ms */
  m->master.compMakeup    = 1.0f;
  m->master.compKnee      = 0.0f;       /* hard knee */
  m->master.gain          = 1.0f;
  m->master.revDecay = juno_master_field_default[JUNO_MASTER_REV_DECAY];
  m->master.revDamp = juno_master_field_default[JUNO_MASTER_REV_DAMP];
  m->master.revLowCut = juno_master_field_default[JUNO_MASTER_REV_LOW_CUT];
  m->master.revReturn = juno_master_field_default[JUNO_MASTER_REV_RETURN];
  mix_master_set_times(&m->master, sr);

  m->busL = (float *)calloc((size_t)maxBlock, sizeof(float));
  m->busR = (float *)calloc((size_t)maxBlock, sizeof(float));
  m->sendL = (float *)calloc((size_t)maxBlock, sizeof(float));
  m->sendR = (float *)calloc((size_t)maxBlock, sizeof(float));
  if (!m->busL || !m->busR || !m->sendL || !m->sendR) { mixer_free(m); return JUNO_ERR; }

  /*  The transport's line is fixed-size, not block-size: it is a delay, and its
   *  length is set by the depth band, not by how the host chunks audio.      */
  m->master.drift.len = MIX_DRIFT_LEN;
  m->master.drift.wowHz = MIX_WOW_HZ;
  m->master.drift.flutterHz = MIX_FLUTTER_HZ;
  m->master.drift.depth = 0.0f;          /* bypassed: the goldens depend on it */
  m->master.drift.bufL = (float *)calloc(MIX_DRIFT_LEN, sizeof(float));
  m->master.drift.bufR = (float *)calloc(MIX_DRIFT_LEN, sizeof(float));
  if (!m->master.drift.bufL || !m->master.drift.bufR) { mixer_free(m); return JUNO_ERR; }

  for (i = 0; i < nstrips; i++) {
    MixStrip *s = &m->strips[i];
    s->roomSend    = -1.0f;
    s->enabled     = 1;
    s->delayIdle   = 0;
    s->fxIdle      = 0;
    s->level       = 1.0f;
    s->pan         = 0.0f;
    s->midiChannel = i + 1;          /* MIDI channel N drives strip N */
    s->mono   = (float *)calloc((size_t)maxBlock, sizeof(float));
    s->tmpL   = (float *)calloc((size_t)maxBlock, sizeof(float));
    s->tmpR   = (float *)calloc((size_t)maxBlock, sizeof(float));
    s->stageL = (float *)calloc((size_t)maxBlock, sizeof(float));
    s->stageR = (float *)calloc((size_t)maxBlock, sizeof(float));
    if (!s->mono || !s->tmpL || !s->tmpR || !s->stageL || !s->stageR) {
      mixer_free(m); return JUNO_ERR;
    }
    if (juno_engine_init_budget(&s->engine, sr, maxBlock, stream) != JUNO_OK) {
      mixer_free(m); return JUNO_ERR;
    }
    if (juno_chorus_init(&s->chorus, sr) != JUNO_OK) { mixer_free(m); return JUNO_ERR; }
    if (juno_delay_init_max(&s->delay, sr, delay_max_s) != JUNO_OK) {
      mixer_free(m); return JUNO_ERR;
    }
    /* the chorus follows the patch, as the reference's does */
    juno_chorus_set_mode(&s->chorus, (int)s->engine.params[JUNO_CHORUS]);
  }
  if (reverb && juno_reverb_init(&m->busReverb, sr) != JUNO_OK) {
    mixer_free(m);
    return JUNO_ERR;
  }
  return JUNO_OK;
}

static size_t floats_bytes(const float *p, int n) {
  if (!p || n <= 0) return 0;
  return (size_t)n * sizeof(float);
}

size_t mixer_heap_bytes(const Mixer *m) {
  size_t n = 0;
  int i, k;
  if (!m || !m->strips) return 0;
  n += (size_t)m->nstrips * sizeof(MixStrip);
  n += floats_bytes(m->busL, m->maxBlock);
  n += floats_bytes(m->busR, m->maxBlock);
  n += floats_bytes(m->sendL, m->maxBlock);
  n += floats_bytes(m->sendR, m->maxBlock);
  n += floats_bytes(m->master.drift.bufL, m->master.drift.len);
  n += floats_bytes(m->master.drift.bufR, m->master.drift.len);
  for (i = 0; i < m->nstrips; i++) {
    const MixStrip *s = &m->strips[i];
    n += floats_bytes(s->mono, m->maxBlock);
    n += floats_bytes(s->tmpL, m->maxBlock);
    n += floats_bytes(s->tmpR, m->maxBlock);
    n += floats_bytes(s->stageL, m->maxBlock);
    n += floats_bytes(s->stageR, m->maxBlock);
    n += floats_bytes(s->engine.mono, s->engine.monoCap);
    n += floats_bytes(s->chorus.bufA, s->chorus.size);
    n += floats_bytes(s->chorus.bufB, s->chorus.size);
    n += floats_bytes(s->chorus.halfMono, s->chorus.halfCap);
    n += floats_bytes(s->chorus.halfL, s->chorus.halfCap);
    n += floats_bytes(s->chorus.halfR, s->chorus.halfCap);
    n += floats_bytes(s->delay.buf, s->delay.size);
  }
  {
    const JunoReverb *r = &m->busReverb;
    for (k = 0; k < JUNO_RV_LINES; k++) n += floats_bytes(r->buf[k], r->len[k]);
    for (k = 0; k < JUNO_RV_AP; k++) {
      n += floats_bytes(r->apL[k].buf, r->apL[k].size);
      n += floats_bytes(r->apR[k].buf, r->apR[k].size);
    }
    n += floats_bytes(r->preL, r->preLenL);
    n += floats_bytes(r->preR, r->preLenR);
    n += floats_bytes(r->halfInL, r->halfCap);
    n += floats_bytes(r->halfInR, r->halfCap);
    n += floats_bytes(r->halfOutL, r->halfCap);
    n += floats_bytes(r->halfOutR, r->halfCap);
    n += floats_bytes(r->halfSendL, r->halfCap);
    n += floats_bytes(r->halfSendR, r->halfCap);
  }
  return n;
}

void mixer_panic(Mixer *m) {
  int i;
  if (!m || !m->strips) return;
  for (i = 0; i < m->nstrips; i++) mix_strip_panic(&m->strips[i]);
  juno_reverb_reset(&m->busReverb);
  m->roomTail = 0;
}

void mixer_free(Mixer *m) {
  int i;
  if (!m) return;
  if (m->strips) {
    for (i = 0; i < m->nstrips; i++) {
      MixStrip *s = &m->strips[i];
      juno_engine_free(&s->engine);
      juno_chorus_free(&s->chorus);
      free(s->mono);   s->mono = NULL;
      free(s->tmpL);   s->tmpL = NULL;
      free(s->tmpR);   s->tmpR = NULL;
      free(s->stageL); s->stageL = NULL;
      free(s->stageR); s->stageR = NULL;
      juno_delay_free(&s->delay);
    }
    free(m->strips);
    m->strips = NULL;
  }
  juno_reverb_free(&m->busReverb);
  free(m->busL); m->busL = NULL;
  free(m->busR); m->busR = NULL;
  free(m->sendL); m->sendL = NULL;
  free(m->sendR); m->sendR = NULL;
  free(m->master.drift.bufL); m->master.drift.bufL = NULL;
  free(m->master.drift.bufR); m->master.drift.bufR = NULL;
}

float mix_master_trim_db(float outGain) {
  if (!(outGain > 0.0f)) return -180.0f;
  return (float)(20.0f * juno_log10f((float)outGain));
}

void mixer_note_on(Mixer *m, int channel, int note, float vel) {
  int i;
  for (i = 0; i < m->nstrips; i++) {
    MixStrip *s = &m->strips[i];
    if (s->midiChannel == channel && s->enabled) juno_engine_note_on(&s->engine, note, vel);
  }
}

void mixer_note_off(Mixer *m, int channel, int note) {
  int i;
  for (i = 0; i < m->nstrips; i++) {
    MixStrip *s = &m->strips[i];
    if (s->midiChannel == channel) juno_engine_note_off(&s->engine, note);
  }
}

/* --- the tape stage ------------------------------------------------------- */

/*  One-pole coefficient for a corner frequency. Named separately from time_coef
 *  because a frequency and a time constant are not the same quantity and mixing
 *  them up is a silent factor of 2*pi. */
static float hz_coef(float hz, float sr) {
  if (!(hz > 0.0f) || !(sr > 0.0f)) return 1.0f;
  if (hz > sr * 0.49f) hz = sr * 0.49f;
  return (float)(1.0f - fm_expf(-2.0f * MIX_PI * hz / sr));
}

void mix_master_set_tape(MixMaster *mm, float amount, float tone) {
  mm->tape.amtTarget = juno_clampf(amount, 0.0f, 1.0f);
  mm->tape.tone      = juno_clampf(tone,   0.0f, 1.0f);
}

/* --- the transport (wow and flutter) -------------------------------------- */

void mix_master_set_drift(MixMaster *mm, float depth, float wowHz,
                          float flutterHz, float sr) {
  if (!mm) return;
  /*  Clamped to the musical band, not to 0..1. Depth is a pitch deviation: at
   *  0.02 the device is 34 cents out and no patch choice can rescue it, and a
   *  negative depth would just be a phase swap. Zero is legal and is the
   *  bypass.                                                               */
  mm->drift.wowHz     = wowHz     > 0.0f ? wowHz     : MIX_WOW_HZ;
  mm->drift.flutterHz = flutterHz > 0.0f ? flutterHz : MIX_FLUTTER_HZ;
  /*  The ceiling is set by the RING, not by taste. The excursion is
   *      a = d * sr / (2*pi*f)   for each component,
   *  so the depth the line can hold is the one where the two excursions just fit
   *  inside the mean delay:
   *      d_max = 2 * (base - 2) * 2*pi / (sr * (1/wow + 1/flutter))
   *  (the 2 is the same half-each split the stage applies).
   *  At 44.1 kHz, 128 samples and the default rates that is 0.0045 -- 7.7
   *  cents, already past the top of the musical band. Clamping here rather than
   *  at a round number means a caller cannot ask for a depth that the stage
   *  would silently flatten against the end of the buffer.               */
  {
    float dmax = 0.004f;
    const int base = mm->drift.len / 2;
    if (base > 2 && sr > 0.0f) {
      const float inv = 1.0f / mm->drift.wowHz + 1.0f / mm->drift.flutterHz;
      dmax = 2.0f * (float)(base - 2) * 2.0f * MIX_PI / (sr * inv);
    }
    mm->drift.depth = juno_clampf(depth, 0.0f, dmax);
  }
}

/*  Linear interpolation between two taps. A rounded read would quantise the
 *  pitch into steps of 1 sample, which at depth 0.002 is 25 discrete positions
 *  for the whole wow cycle -- a staircase, heard as grain. */
static float drift_tap(const float *b, int len, float pos) {
  int i0 = (int)pos;
  float f = pos - (float)i0;
  int i1;
  i0 &= (len - 1);
  i1 = (i0 + 1) & (len - 1);
  return b[i0] + f * (b[i1] - b[i0]);
}

/*  The transport, in place. Returns immediately when depth is 0, so bypass is
 *  exact and the stage costs nothing -- the same contract as mix_tape_process. */
static void mix_drift_process(MixDrift *d, float *L, float *R, int n, float sr,
                              float wowHz, float flutterHz) {
  const float twoPi = 2.0f * MIX_PI;
  const float invSr = 1.0f / sr;
  const float wowInc = twoPi * wowHz * invSr;
  const float fltInc = twoPi * flutterHz * invSr;
  /*  Excursion in samples for each component at its own rate. The PITCH
   *  deviation of one component is a*2*pi*f/sr, so to give both the same
   *  deviation per unit amplitude the excursions differ by the ratio of the
   *  rates -- which is why flutter's is 20x smaller and not audible as depth.
   *
   *  The 0.5 matters. `depth` is the deviation of the COMBINED signal, as a
   *  tape spec quotes it, and the two slopes ADD when the sines are in phase:
   *  without the 0.5 the stage measured 6.1 cents when asked for 2.6 (checked
   *  by zero-crossing on a 1 kHz tone). Each component gets half.        */
  const float aWow = 0.5f * d->depth * sr / (twoPi * wowHz);
  const float aFlt = 0.5f * d->depth * sr / (twoPi * flutterHz);
  const float base = (float)(d->len / 2);
  float wp = d->wowPhase, fp = d->flutterPhase;
  int pos = d->pos;
  int i;

  if (!(d->depth > 1e-9f) || !d->bufL || !d->bufR) return;   /* bit-exact */

  /*  Fill the line from the first real signal instead of leaving it zeroed.
   *
   *  The mean read is `base` = half the ring, so a calloc'd line outputs
   *  SILENCE for its first base samples and then fades in as it fills -- 64
   *  samples, 1.45 ms, of missing signal on the very first sound the device
   *  ever makes. That is the same defect the compressor avoids with `primed`,
   *  and it measured as a fixed 0.0955 peak in the first 512 samples,
   *  identical on every boot because it is independent of depth.
   *
   *  Writing the block's first frame across the whole line is honest: the
   *  pre-roll is unknowable, and a constant is what the tape would have been
   *  holding before the first note. It also cannot click, because the read is
   *  still continuous.                                                     */
  if (!d->primed) {
    int k;
    for (k = 0; k < d->len; k++) { d->bufL[k] = L[0]; d->bufR[k] = R[0]; }
    d->primed = 1;
  }

  for (i = 0; i < n; i++) {
    float delay;
    wp += wowInc;  if (wp >= twoPi) wp -= twoPi;
    fp += fltInc;  if (fp >= twoPi) fp -= twoPi;

    /*  A NEGATIVE delay would read AHEAD of the write cursor, i.e. the future,
     *  which is not tape and not implementable. base keeps the mean far enough
     *  back that the excursion never crosses zero.                      */
    delay = base + aWow * fm_sinf(wp) + aFlt * fm_sinf(fp);
    if (delay < 1.0f) delay = 1.0f;
    if (delay > (float)(d->len - 2)) delay = (float)(d->len - 2);

    /* Write first, then read: the read is always at least 1 sample behind. */
    d->bufL[pos] = L[i];
    d->bufR[pos] = R[i];
    L[i] = drift_tap(d->bufL, d->len, (float)pos - delay);
    R[i] = drift_tap(d->bufR, d->len, (float)pos - delay);

    pos = (pos + 1) & (d->len - 1);
  }

  d->wowPhase = wp; d->flutterPhase = fp; d->pos = pos;
}

/*  The tape stage, in place, scaled by `amt` (0..1).
 *
 *  Every coefficient is derived from the sample rate, so 48 kHz and 44.1 kHz
 *  sound the same. When amt is 0 on entry and 0 on the ramp target the function
 *  returns immediately and the buffer is untouched -- that is what keeps the
 *  goldens bit-exact with the stage present.
 */
/*  Measured level compensation for the tape stage, indexed by amount.
 *
 *  Each entry is the additional makeup, beyond 1/(gain*tanh'(bias)), needed to
 *  leave the RMS of a three-note chord through the whole mixer unchanged. Read
 *  off /tmp/comp.c, which rendered the demo patch with tape bypassed and then
 *  again through the curve at six amount values. Interpolated, because a lookup
 *  with a dozen measured points is honest and a fitted polynomial is a guess
 *  wearing a formula's clothes.
 *
 *  Measured with the demo patch at rms 0.0490 and peak 0.285. Material much
 *  louder than that will compress and end up quieter; material much quieter will
 *  stay closer to clean. That is a tape machine's behaviour, not a defect. */
static float tape_makeup(float a) {
  static const float A[5] = { 0.00f, 0.25f, 0.50f, 0.75f, 1.00f };
  static const float M[5] = { 1.00f, 0.923f, 0.966f, 1.011f, 1.055f };
  int i;
  if (a <= A[0]) return M[0];
  if (a >= A[4]) return M[4];
  for (i = 0; i < 4; i++) {
    if (a <= A[i + 1]) {
      const float f = (a - A[i]) / (A[i + 1] - A[i]);
      return M[i] + (M[i + 1] - M[i]) * f;
    }
  }
  return M[4];
}

static void mix_tape_process(MixTape *t, float *L, float *R, int n, float sr) {
  /*  These depend on the sample rate and never on the amount, so they are computed
   *  per block. hz_coef() contains an exp() and was originally called from inside
   *  the sample loop; at 16 strips that is 384 transcendental calls per block for
   *  three numbers that never change. */
  const float bumpC = hz_coef(70.0f, sr);        /* head bump             */
  const float emC   = hz_coef(3200.0f, sr);      /* record/play emphasis  */
  const float dcC   = hz_coef(8.0f, sr);         /* dc blocker            */
  const float amt0  = t->amt;
  const float amtT  = t->amtTarget;
  const float tone  = t->tone;
  float bumpL = t->bumpL, bumpR = t->bumpR;
  float preL  = t->preL,  preR  = t->preR;
  float deL   = t->deL,   deR   = t->deR;
  float dcL   = t->dcL,   dcR   = t->dcR;
  /*  A local copy of the ramp position, advanced per sample. `t->amt` stays the
   *  position and `t->amtTarget` the goal -- publishing the TARGET back into `amt`
   *  is what made the ramp restart from the goal on every call, so its shape
   *  depended on the block size.                                            */
  float aRamp = amt0;
  /*  The ramp advances per SAMPLE TOWARDS THE TARGET, not in n equal steps.
   *
   *  Dividing the distance by the block length makes the ramp duration a property
   *  of how the host chops time up: a 128-frame block and eight 16-frame blocks
   *  move the amount at different rates through the same frames, so the same music
   *  renders differently at a different block size. Measured: 2047 of 2048 samples
   *  differed between 128- and 16-frame rendering, entirely from this line -- the
   *  chorus, delay and reverb were all already clean.
   *
   *  One-pole towards the target with a time constant, so the behaviour is the same
   *  in every block size and a control move still cannot click.               */
  const float aRate = (float)(1.0f - fm_expf(-1.0f / (0.010f * sr)));   /* ~10 ms */
  int i;

  if (amt0 <= 1e-6f && amtT <= 1e-6f) { t->amt = 0.0f; return; }   /* bit-exact */

  for (i = 0; i < n; i++) {
    /*  Per-sample amount, so the amount of the stage follows the knob smoothly.
     *  Constants that depend on it are recomputed per sample: they are a handful
     *  of multiplies, and hoisting them per block is what makes a ramped effect
     *  step at the block rate instead of ramping.                              */
    aRamp += (amtT - aRamp) * aRate;
    {
    const float a = aRamp;
    /*  TONE moves the balance between the low-end lift and the top-end softening.
     *  At 0 the head bump is full and the top is barely touched; at 1 the bump is
     *  halved and the emphasis (which is what softens the top) is doubled. The
     *  first version of this used tone only to scale the bump, so the knob did
     *  something to the bass and nothing to the treble -- half a tone control.  */
    const float hb     = 0.55f * a * (1.0f - 0.5f * tone);
    const float em     = 0.90f * a * (0.3f + 1.4f * tone);
    /*  OPERATING LEVEL, the thing the first version of this stage was missing.
     *
     *  It was fed whatever the mixer happened to produce -- a bus peaking around
     *  0.28 -- while tanh's knee sits near 1.0. The curve was being touched so
     *  lightly that switching the stage on changed the output by 21 dB less than
     *  the signal itself: measurably working (93% of samples moved) and audibly
     *  inaudible. That is what "I hear no difference" was.
     *
     *  Real tape does not work that way: you set the RECORD LEVEL, and 0 VU is a
     *  nominal fluxivity rather than "whatever arrived". So the stage has its own
     *  operating level, scaled by amount: 1.25 at amount 0 (a mathematical
     *  identity, which is what keeps amount 0 an exact bypass) rising to 8.25 at
     *  amount 1. At 8.25 the bus's 0.28 peak lands at 2.3 into the curve, which
     *  is genuinely on the knee and about -11 dB of third harmonic.
     *
     *  The bias stays small on purpose. Sweeping it showed that past ~0.2 the
     *  second harmonic overtakes the third and the stage stops sounding like a
     *  tape and starts sounding broken. It also costs DC roughly 1:1.           */
    const float gain   = 1.25f + 7.0f * a;
    const float bias   = 0.10f * a;              /* asymmetry -> even harmonics */
    const float slope  = 1.0f - bias * bias;     /* tanh' at the bias point     */
    const float biasC  = juno_fast_tanh(bias);  /* crosses zero at zero        */
    /*  Makeup that keeps the stage LEVEL-NEUTRAL on real material. Driving a
     *  signal harder makes it quieter as well as fatter; without this, turning
     *  tape up is mostly a volume drop and the character is the part you cannot
     *  hear. The table is measured: for each amount it is the makeup that
     *  restores the previous RMS on a three-note chord through the whole mixer.
     *  A closed form was tried first and was wrong by 0.2 dB at the low end. */
    const float makeup = tape_makeup(a) / (gain * slope);
    float l = L[i], r = R[i], yl, yr;

    /* 1. head bump: a low shelf near 70 Hz. Tone trades some of the lift for a
          gentler top end, which is the difference between fierce and warm. */
    bumpL += bumpC * (l - bumpL);
    bumpR += bumpC * (r - bumpR);
    l += hb * bumpL;
    r += hb * bumpR;

    /* 2. record emphasis: a PARTIAL HF boost into the saturator (the difference
          form, l - pre), so the top end meets the curve first. That is what tape
          does, and it is why tape softens cymbals instead of fuzzing the bass. */
    preL += emC * (l - preL);
    preR += emC * (r - preR);
    l += em * (l - preL);
    r += em * (r - preR);

    /* 3. asymmetric saturation, gain-matched so engaging it does not jump level */
    yl = (juno_fast_tanh(gain * l + bias) - biasC) * makeup;
    yr = (juno_fast_tanh(gain * r + bias) - biasC) * makeup;

    /* 4. play emphasis: the same difference form, subtracted -- the inverse */
    deL += emC * (yl - deL);
    deR += emC * (yr - deR);
    yl -= em * (yl - deL);
    yr -= em * (yr - deR);

    /* 5. dc blocker: asymmetry always costs a DC offset, and DC on a bus is a
          loudspeaker excursion rather than a sound. */
    dcL += dcC * (yl - dcL);
    dcR += dcC * (yr - dcR);
    yl -= dcL;
    yr -= dcR;

    L[i] = yl;
    R[i] = yr;
    }   /* end of the per-sample block */
  }

  t->amt   = aRamp;      /* the POSITION, not the target */
  t->bumpL = bumpL; t->bumpR = bumpR;
  t->preL  = preL;  t->preR  = preR;
  t->deL   = deL;   t->deR   = deR;
  t->dcL   = dcL;   t->dcR   = dcR;
}

/* --- the master bus ------------------------------------------------------- */

static float db_to_lin(float db) { return (float)fm_powf(10.0f, (float)db / 20.0f); }
static float lin_to_db(float lin) {
  return lin > 1e-9f ? (float)(20.0f * juno_log10f((float)lin)) : -180.0f;
}

/*  One-pole coefficient for a time constant, in samples.
 *
 *  The 1.0 return is the whole point of this function. A time of 0 means
 *  "instant", and the coefficient for "instant" is 1 -- jump straight there.
 *  Returning 0 instead, which is what exp(-1/0) tempts you into, means "never
 *  move": an instant-attack peak limiter silently became a compressor that did
 *  nothing at all. It took a measurement to see it, because the code looked
 *  like a guard. */
static float time_coef(float seconds, float sr) {
  if (!(seconds > 0.0f) || !(sr > 0.0f)) return 1.0f;   /* 0 => instant */
  return (float)(1.0f - fm_expf(-1.0f / (seconds * sr)));
}

void mix_master_set_times(MixMaster *mm, float sr) {
  mm->atkCoef = time_coef((float)mm->compAttack,  sr);
  mm->relCoef = time_coef((float)mm->compRelease, sr);
}

/*  Static gain-reduction curve, in dB, for a signal at `peak` (linear).
 *  Above the threshold the input is divided by `ratio`: 4:1 means 12 dB over
 *  becomes 3 dB over. A soft knee bends the last `knee` dB into it, which is
 *  what stops a compressor from sounding like a gate on a slowly rising pad. */
float mix_master_gr_db(const MixMaster *mm, float peak) {
  const float thr = mm->compThreshold > 1e-6f ? mm->compThreshold : 1e-6f;
  const float ratio = mm->compRatio > 1.0f ? mm->compRatio : 1.0f;
  const float knee = mm->compKnee > 0.0f ? mm->compKnee : 0.0f;
  const float x = lin_to_db(peak);
  const float t = lin_to_db(thr);
  float over;

  if (x <= t - knee * 0.5f) return 0.0f;
  if (knee > 0.0f && x < t + knee * 0.5f) {
    const float d = x - (t - knee * 0.5f);
    return -(1.0f - 1.0f / ratio) * (d * d) / (2.0f * knee);
  }
  over = x - t;
  return -over * (1.0f - 1.0f / ratio);
}

/* --- savable state: the two field tables in juno_state.h ------------------ */

/*  These live here, next to the fields they touch, rather than in a new .c file:
 *  every one of them is a rule about THIS file's semantics (which member is the
 *  ramp position, which setter has derived state), and splitting them out is how
 *  a rule ends up in a file nobody reads when they change the DSP.
 *
 *  The setters go through the same entry points the DSP uses -- mix_pan_gains'
 *  clamp, mix_master_set_tape, mix_master_set_times -- rather than writing the
 *  members directly. A recall path that writes members directly is a second
 *  implementation of every rule, and the first thing it gets wrong is the tape
 *  ramp (amt is a POSITION; the setting is amtTarget).
 */

void mix_strip_set_mix(MixStrip *s, int f, float v) {
  if (!s) return;
  switch (f) {
    case JUNO_PATCH_LEVEL:   s->level   = juno_clampf(v, 0.0f, 1.0f); break;
    /*  The pan clamps identically to mix_pan_gains' test, which is the single
     *  clamp the PAN LAW itself applies. If this setter ever disagrees with it,
     *  the saved value and the gain actually used differ, silently.          */
    case JUNO_PATCH_PAN:     s->pan     = (v < -1.0f) ? -1.0f : ((v > 1.0f) ? 1.0f : v); break;
    case JUNO_PATCH_ENABLED: s->enabled = v != 0.0f; break;
    /*  1..16. Channel 0 is not a channel: mixer_note_on compares for equality,
     *  so a strip left on 0 can never be played and nothing reports it.       */
    case JUNO_PATCH_MIDI_CHANNEL:
      s->midiChannel = (v < 1.0f) ? 1 : ((v > 16.0f) ? 16 : (int)v);
      break;
    /*  Source selection and the host SAMPLE root belong to juno_abi.c.
     *  The lower-level mixer has no host-asset registry or PCM lifetime.   */
    default: break;   /* JUNO_PATCH_SOUND / JUNO_PATCH_ROOT_NOTE: see juno_abi.c */
  }
}

float mix_strip_get_mix(const MixStrip *s, int f) {
  if (!s) return 0.0f;
  switch (f) {
    case JUNO_PATCH_LEVEL:        return s->level;
    case JUNO_PATCH_PAN:          return s->pan;
    case JUNO_PATCH_ENABLED:      return s->enabled ? 1.0f : 0.0f;
    case JUNO_PATCH_MIDI_CHANNEL: return (float)s->midiChannel;
    default:                      return 0.0f;
  }
}

void mix_master_set(MixMaster *mm, int f, float v, float sr) {
  if (!mm) return;
  switch (f) {
    /*  0 or a negative ceiling silences the bus by arithmetic rather than by
     *  intent, and above 1.0 the "last resort" clamp in mix_master_process
     *  becomes the limiter instead of the ceiling. Both are defects, not
     *  settings.                                                             */
    case JUNO_MASTER_CEILING:      mm->ceiling = juno_clampf(v, 0.01f, 1.0f); break;
    /*  1e-4 is about -80 dB: silent in practice, but a number that stores and
     *  reads back, so a host can round-trip what it wrote. 1.0 is exactly unity. */
    case JUNO_MASTER_OUT_GAIN:     mm->outGain = v > 1e-4f ? v : 1e-4f; break;
    case JUNO_MASTER_TAPE_AMOUNT:
    case JUNO_MASTER_TAPE_TONE:
      /*  go through the setter: it owns the 0..1 clamp AND the ramp target */
      mix_master_set_tape(mm,
                          f == JUNO_MASTER_TAPE_AMOUNT ? v : mm->tape.amtTarget,
                          f == JUNO_MASTER_TAPE_TONE   ? v : mm->tape.tone);
      break;
    case JUNO_MASTER_REV_DECAY:   mm->revDecay = juno_clampf(v, 0, 1); return;
    case JUNO_MASTER_REV_DAMP:    mm->revDamp = juno_clampf(v, 0, 1); return;
    case JUNO_MASTER_REV_LOW_CUT: mm->revLowCut = juno_clampf(v, 0, 1); return;
    case JUNO_MASTER_REV_RETURN:  mm->revReturn = juno_clampf(v, 0, 1); return;
    case JUNO_MASTER_COMP_ON:        mm->compOn = v != 0.0f; break;
    case JUNO_MASTER_COMP_THRESHOLD: mm->compThreshold = juno_clampf(v, 0.001f, 1.0f); break;
    case JUNO_MASTER_COMP_RATIO:     mm->compRatio = juno_clampf(v, 1.0f, 20.0f); break;
      /*  0 is legitimate and means instant (time_coef returns 1.0), but a
       *  negative time would invert the smoothing.                          */
    case JUNO_MASTER_COMP_ATTACK:    mm->compAttack  = v > 0.0f ? v : 0.0f; break;
    case JUNO_MASTER_COMP_RELEASE:   mm->compRelease = v > 0.0f ? v : 0.0f; break;
    case JUNO_MASTER_COMP_MAKEUP:    mm->compMakeup  = v > 0.0f ? v : 0.0f; break;
    case JUNO_MASTER_COMP_KNEE:      mm->compKnee    = v > 0.0f ? v : 0.0f; break;
    default: return;
  }
  mix_master_set_times(mm, sr);
}

float mix_master_get(const MixMaster *mm, int f) {
  if (!mm) return 0.0f;
  switch (f) {
    case JUNO_MASTER_CEILING:        return mm->ceiling;
    case JUNO_MASTER_OUT_GAIN:       return mm->outGain;
    /*  amtTarget, NOT amt. amt is where the 10 ms ramp happens to be this
     *  sample; saving it saves a moment mid-knob-move, and recall returns the
     *  sound part-way to a setting that was never asked for.               */
    case JUNO_MASTER_TAPE_AMOUNT:    return mm->tape.amtTarget;
    case JUNO_MASTER_TAPE_TONE:      return mm->tape.tone;
    case JUNO_MASTER_REV_DECAY:   return mm->revDecay;
    case JUNO_MASTER_REV_DAMP:    return mm->revDamp;
    case JUNO_MASTER_REV_LOW_CUT: return mm->revLowCut;
    case JUNO_MASTER_REV_RETURN:  return mm->revReturn;
    case JUNO_MASTER_COMP_ON:        return mm->compOn ? 1.0f : 0.0f;
    case JUNO_MASTER_COMP_THRESHOLD: return mm->compThreshold;
    case JUNO_MASTER_COMP_RATIO:     return mm->compRatio;
    case JUNO_MASTER_COMP_ATTACK:    return mm->compAttack;
    case JUNO_MASTER_COMP_RELEASE:   return mm->compRelease;
    case JUNO_MASTER_COMP_MAKEUP:    return mm->compMakeup;
    case JUNO_MASTER_COMP_KNEE:      return mm->compKnee;
    default:                         return 0.0f;
  }
}

/*  The master chain on its own, for hosts that have a bus of their own and for
 *  tests that need to feed it a known signal. Bypassed stages are exactly that:
 *  tape amount 0 leaves the tape stage alone, compOn 0 leaves the gain at 1. */
void mix_master_process(MixMaster *mm, float *L, float *R, int n, float sr) {
  int i;
  const float ceil_  = mm->ceiling;
  const int   comp   = mm->compOn != 0;
  const float makeup = mm->compMakeup > 0.0f ? mm->compMakeup : 1.0f;
  const float atk    = mm->atkCoef;
  const float rel    = mm->relCoef;
  const float outGain = mm->outGain > 0.0f ? mm->outGain : 1.0f;
  float env = mm->env, gain = mm->gain;

  (void)sr;

  /* 0. transport: wow and flutter, ONE servo for the whole device. First in the
        chain because it is the medium: the tape stage and the compressor should
        both see the signal as it comes off the capstan. Depth 0 returns at
        once, so the default and the tests are untouched.                  */
  mix_drift_process(&mm->drift, L, R, n, sr, mm->drift.wowHz, mm->drift.flutterHz);

  /* 1. tape / transformer: the medium the mix is printed to, before the
        compressor so that the compressor hears the glued signal.        */
  mix_tape_process(&mm->tape, L, R, n, sr);

  if (!comp) {
    /* Limiter, trim and the last-resort clamp. Compressor off is the default,
     * and that path is the one eight voices plus the room have to fit in. */
#ifdef JULIE46_DEVICE
    PLAT_FAR(mix_master_run)(L, R, n, ceil_, outGain);
#else
    mix_master_run(L, R, n, ceil_, outGain);
#endif
    return;
  }

  if (!mm->primed) {
    /*  First block: settle on the correct gain immediately instead of letting
     *  the detector ramp in from zero, which would be a gain swell on the first
     *  10 ms of the very first sound the device ever makes. */
    env  = 0.0f;
    gain = 1.0f;
    mm->primed = 1;
  }

  for (i = 0; i < n; i++) {
    float l = L[i];
    float r = R[i];

    /* 1. compressor: ONE detector and ONE gain for BOTH channels.
          det = max(|L|,|R|) is what makes it stereo-linked: a loud left ducks
          the right by the same amount, so the image never shifts.          */
    {
      const float det = fm_fabsf(l) > fm_fabsf(r) ? fm_fabsf(l) : fm_fabsf(r);
      const float k   = det > env ? atk : rel;      /* attack up, release down */
      env += (det - env) * k;
      /*  The envelope is the smoothed quantity; the gain follows it STATICALLY.
       *  Smoothing twice (env, then gain again toward the target) multiplies two
       *  time constants into one much slower response -- measured as an 8 ms
       *  attack reading +0.63 dB where 4:1 at -3 dBFS must give -5.6 dB. */
      gain = db_to_lin(mix_master_gr_db(mm, env));
      l *= gain * makeup;
      r *= gain * makeup;
    }

    L[i] = l;
    R[i] = r;
  }

  mm->env  = env;
  mm->gain = gain;

  for (i = 0; i < n; i++) {
    float l = L[i];
    float r = R[i];
    if (l >  ceil_) l =  ceil_;
    if (l < -ceil_) l = -ceil_;
    if (r >  ceil_) r =  ceil_;
    if (r < -ceil_) r = -ceil_;
    l *= outGain;
    r *= outGain;
    if (l >  1.0f) l =  1.0f;
    if (l < -1.0f) l = -1.0f;
    if (r >  1.0f) r =  1.0f;
    if (r < -1.0f) r = -1.0f;
    L[i] = MIX_ISFINITE(l) ? l : 0.0f;
    R[i] = MIX_ISFINITE(r) ? r : 0.0f;
  }
}

MIX_HOT static void mix_master_run(float *L, float *R, int n,
                                   float ceil_, float outGain) {
  int i;
  for (i = 0; i < n; i++) {
    float l = L[i];
    float r = R[i];
    if (l >  ceil_) l =  ceil_;
    if (l < -ceil_) l = -ceil_;
    if (r >  ceil_) r =  ceil_;
    if (r < -ceil_) r = -ceil_;
    l *= outGain;
    r *= outGain;
    if (l >  1.0f) l =  1.0f;
    if (l < -1.0f) l = -1.0f;
    if (r >  1.0f) r =  1.0f;
    if (r < -1.0f) r = -1.0f;
    /* Local finite check: RAM code cannot call flash julie_isfinitef. */
    L[i] = (l == l) ? l : 0.0f;
    R[i] = (r == r) ? r : 0.0f;
  }
}

int mixer_render(Mixer *m, float *outL, float *outR, int n) {
  int i;

  if (n <= 0) return JUNO_OK;
  if (n > m->maxBlock) return JUNO_ERR;      /* allocate once, never here */

  /* busL/R are the bypass path. Use the caller's output pair as scratch
   * for the direct part of the room path; no second tank or extra buffers. */
  JunoReverb *room = &m->busReverb;
  const float rate = 1.0f - fm_expf(-1.0f / (0.020f * m->sr));
  int sending = 0;
  memset(m->busL, 0, (size_t)n * sizeof(float));
  memset(m->busR, 0, (size_t)n * sizeof(float));
  memset(m->sendL, 0, (size_t)n * sizeof(float));
  memset(m->sendR, 0, (size_t)n * sizeof(float));
  memset(outL, 0, (size_t)n * sizeof(float));
  memset(outR, 0, (size_t)n * sizeof(float));

  for (i = 0; i < m->nstrips; ++i) {
    MixStrip *s = &m->strips[i];
    if (!s->enabled) {
      s->roomSend = 0.0f;
      if (mix_strip_render(s, NULL, NULL, n) != JUNO_OK) return JUNO_ERR;
      continue;
    }
    if (mix_strip_render(s, s->stageL, s->stageR, n) != JUNO_OK) return JUNO_ERR;
    const float level = s->level;
    const float target = room->primed ? juno_clampf(s->engine.params[JUNO_REVERB], 0, 1) : 0;
    /* No prior audio at startup: use the stored send immediately. */
    float send = s->roomSend < 0 ? target : s->roomSend;
    if (target == 0.0f && send == 0.0f) {
      s->roomSend = 0.0f;
#ifdef JULIE46_DEVICE
      PLAT_FAR(mix_bus_add)(m->busL, m->busR, s->stageL, s->stageR, n, level);
#else
      mix_bus_add(m->busL, m->busR, s->stageL, s->stageR, n, level);
#endif
      continue;
    }

    /* The send includes the delay, pan and level, but not the chorus
     * sweep. Use the original dry law independently on each track:
     * (1 - send) bypasses the room and 0.25 * send stays in its mix. */
    sending = 1;
    float gL, gR;
    mix_pan_gains(s->pan, 0, &gL, &gR);
    const float vol = s->engine.params[JUNO_VOLUME];
    const float gain = s->chorus.dryMix * vol * vol * 1.6f * 0.95f * level;
#ifdef JULIE46_DEVICE
    send = PLAT_FAR(mix_send_run)(m->busL, m->busR, outL, outR, m->sendL, m->sendR,
                                  s->stageL, s->stageR, s->mono, n,
                                  send, target, rate, level, gain, gL, gR);
#else
    send = mix_send_run(m->busL, m->busR, outL, outR, m->sendL, m->sendR,
                        s->stageL, s->stageR, s->mono, n,
                        send, target, rate, level, gain, gL, gR);
#endif
    s->roomSend = send;
  }

  /* Drain with zero input after the last send. Never freeze a live tail
   * or clear the other strip's reflections on mute or patch recall. */
  if (sending || m->roomTail > 0) {
    juno_reverb_set_decay(room, m->master.revDecay);
    juno_reverb_set_tone(room, m->master.revDamp, m->master.revLowCut);
    juno_reverb_set_return(room, m->master.revReturn);
    if (!m->roomTail) juno_reverb_latch(room);
    juno_reverb_process(room, outL, outR, outL, outR, n, m->sendL, m->sendR);
#ifdef JULIE46_DEVICE
    PLAT_FAR(mix_wet_add)(m->busL, m->busR, outL, outR, n);
#else
    mix_wet_add(m->busL, m->busR, outL, outR, n);
#endif
    /* At 4 s decay the return can still be audible at the old 5 s
     * cutoff. Drain below -100 dB, without a bulk clear in render. */
    if (sending) m->roomTail = (int)(10.0f * m->sr);
    else m->roomTail = m->roomTail > n ? m->roomTail - n : 0;
  }

  memcpy(outL, m->busL, (size_t)n * sizeof(float));
  memcpy(outR, m->busR, (size_t)n * sizeof(float));
  mix_master_process(&m->master, outL, outR, n, m->sr);
  return JUNO_OK;
}

MIX_HOT static void mix_bus_add(float *busL, float *busR,
                                const float *stageL, const float *stageR,
                                int n, float level) {
  int k;
  for (k = 0; k < n; ++k) {
    busL[k] += stageL[k] * level;
    busR[k] += stageR[k] * level;
  }
}

MIX_HOT static float mix_send_run(float *busL, float *busR, float *outL, float *outR,
                                  float *sendL, float *sendR,
                                  const float *stageL, const float *stageR,
                                  const float *mono, int n,
                                  float send, float target, float rate,
                                  float level, float gain, float gL, float gR) {
  int k;
  for (k = 0; k < n; ++k) {
    float next = send + (target - send) * rate;
    send = (next == send || (target == 0.0f && next < 1e-6f)) ? target : next;
    float l = stageL[k] * level, r = stageR[k] * level;
    busL[k] += l * (1.0f - send);
    busR[k] += r * (1.0f - send);
    outL[k] += l * (0.25f * send);
    outR[k] += r * (0.25f * send);
    float feed = mono[k] * gain * send;
    sendL[k] += feed * gL;
    sendR[k] += feed * gR;
  }
  return send;
}

MIX_HOT static void mix_wet_add(float *busL, float *busR,
                                const float *wetL, const float *wetR, int n) {
  int k;
  for (k = 0; k < n; ++k) {
    busL[k] += wetL[k];
    busR[k] += wetR[k];
  }
}
