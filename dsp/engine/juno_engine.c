/* juno_engine.c — voice allocation, shared LFO, and the render loop.
 *
 * Port of Engine in juno-dsp.js, narrowed to the MONO VOICE CORE. The chorus,
 * the pan and the output stage are not here: they are per-strip state in
 * mixer.h, in the reference's order (chorus -> pan -> volume/clip -> bus).
 * The delay and reverb buses and the master chain arrive in M2.
 *
 * Allocation rules are the reference's, including the parts that exist for
 * measured reasons (unison level compensation) — see the comments.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "juno.h"
#include "juno_params.h"
#ifdef JULIE46_DEVICE
#include "plat.h"
#endif

/* how far apart stacked voices sit; the scale grows with the count so a 2-voice
   stack and a 6-voice stack both fill the same musical width */
static float unison_detune_for(int index, int count, float semis) {
  float t;
  if (count < 2) return 0.0f;
  t = (float)index / (float)(count - 1) * 2.0f - 1.0f;   /* -1 .. +1 */
  return t * semis;
}

/*  THE STRUCTURAL LAW, in one place: which parameters may not take effect while
 *  a note they would reshape is still down. See juno.h for the argument and for
 *  what is deliberately NOT here. */
int juno_param_is_structural(int id) {
  return id == JUNO_POLYPHONY || id == JUNO_UNISON;
}

int juno_engine_init(JunoEngine *e, float sr, int maxBlock) {
  return juno_engine_init_budget(e, sr, maxBlock, 1);
}

int juno_engine_init_budget(JunoEngine *e, float sr, int maxBlock, int stream) {
  int i;
  (void)stream;
  memset(e, 0, sizeof(*e));
  e->sr = sr;
  for (i = 0; i < JUNO_NPARAMS; i++) e->params[i] = juno_param_default[i];
  e->unison = 0;
  e->polyphony = JUNO_MAX_NOTES;    /* the knob is applied below and cannot exceed this */
  e->polyphonyWanted = -1;          /* nothing pending: see juno.h               */
  e->unisonWanted    = -1;
  e->haveLastPitch = 0;
  /*  LFO delay starts UNARMED (0), so the very first note of a patch gets its
   *  delay like every other note.
   *
   *  This was 1.0, and the reason was sound at the time: an earlier attempt to
   *  start at 0 was never re-armed by note-on (re-arming lived in a level test
   *  that ran before the note existed), so the first note ramped in while the
   *  reference had full depth -- a ~5% level difference on every default patch.
   *  Starting at 1.0 papered over that. Once re-arming moved to note-on, the
   *  workaround became the bug: the first note was the one note with no delay.
   *  Reported as "still no LFO delay when a first note has hit".            */
  e->lfoDelayPhase = 0.0f;
  for (i = 0; i < JUNO_MAX_VOICES; i++) juno_voice_init(&e->voices[i], sr, i);
  e->monoCap = maxBlock > 0 ? maxBlock : 256;
  e->mono = (float *)calloc((size_t)e->monoCap, sizeof(float));
  if (!e->mono) return JUNO_ERR;
  /* defaults that have derived state, mirroring Engine's constructor */
  juno_engine_set_param(e, JUNO_POLYPHONY, e->params[JUNO_POLYPHONY]);
  juno_engine_set_param(e, JUNO_UNISON, e->params[JUNO_UNISON]);
  e->width = juno_engine_width(e);
  return JUNO_OK;
}

/*  The engine owns no buffers beyond its mono scratch, so freeing it is one
 *  call. The strip's chorus belongs to the strip (mixer.h) and is freed there:
 *  a chorus is the strip's, because it is what makes the second track. */
void juno_engine_free(JunoEngine *e) {
  free(e->mono); e->mono = NULL;
}

void juno_engine_set_param(JunoEngine *e, int id, float value) {
  if (id < 0 || id >= JUNO_NPARAMS) return;
  e->params[id] = value;
  /* Store both controls as requested, but defer the derived pool shape
   * while a key is held. Asking for the current shape cancels a request. */
  if (id == JUNO_POLYPHONY) {
    /*  1 + round(v*5), then capped at JUNO_MAX_NOTES. 0 -> 1 note. The top of
     *  the knob, which used to be 6, is 4: the fifth key steals.            */
    int notes = juno_polyphony_notes(value);
    if (notes == e->polyphony) e->polyphonyWanted = -1;   /* asked for what is */
    else                       e->polyphonyWanted = notes;
    if (!juno_engine_pool_is_busy(e)) juno_engine_promote_structural(e);
  }
  else if (id == JUNO_CHORUS) e->width = juno_engine_width(e);
  else if (id == JUNO_UNISON) {
    int n = ((int)value) + 1;
    n = (n == 1) ? 0 : n;
    if (n == e->unison) e->unisonWanted = -1;
    else                e->unisonWanted = n;
    /* Both entering and leaving a stack wait for the next key. */
    if (!juno_engine_pool_is_busy(e)) juno_engine_promote_structural(e);
  }
}

float juno_engine_get_param(const JunoEngine *e, int id) {
  if (id < 0 || id >= JUNO_NPARAMS) return 0.0f;
  return e->params[id];
}

int juno_engine_any_active(const JunoEngine *e) {
  int i;
  for (i = 0; i < JUNO_MAX_VOICES; i++) {
    if (e->voices[i].active || e->voices[i].fadeLeft) return 1;
  }
  return 0;
}

static int held(const JunoVoice *v) {
  return v->active && v->env.stage != JUNO_ENV_RELEASE;
}

int juno_engine_pool_is_busy(const JunoEngine *e) {
  int i;
  for (i = 0; i < JUNO_MAX_VOICES; i++) {
    if (held(&e->voices[i])) return 1;
  }
  return 0;
}

static int pick_voice(JunoEngine *e, int note) {
  int i;
  JunoVoice *v;
  /*  Bounded by polyphony, not by JUNO_MAX_VOICES: slots at or above the bound
   *  are not part of this sound's voice pool at all. Everything below reads
   *  `bound`, so there is one number to get right instead of five loops.
   *
   *  `best = 0` rather than an index into the stolen range would be a bug if
   *  the bound could be 0; juno_engine_set_polyphony() stops that happening. */
  const int bound = (e->polyphony >= 1 && e->polyphony <= JUNO_MAX_VOICES)
                        ? e->polyphony : JUNO_MAX_VOICES;
  /*  The same key, including one that is still releasing. A second copy of
   *  the same pitch starts at a different phase and the two cancel, which
   *  is the stutter when a pad is played again before the tail is gone.
   *  A different key still overlaps: it does not match here. */
  for (i = 0; i < bound; i++) {
    v = &e->voices[i];
    if (v->active && v->note == note) return i;
  }
  for (i = 0; i < bound; i++) {
    if (!e->voices[i].active) return i;
  }
  /*  The pool is full of notes that are still held. Drop the oldest one.
   *  The quietest voice is the wrong choice: a note that just started is
   *  still near silence, so stealing by level keeps the old notes and throws
   *  away the new one. A voice that is already releasing is older than any
   *  held key and is taken first, if one is still around. */
  {
    int best = 0, bestRelease = -1;
    uint32_t oldest = 0xffffffffu, oldestRelease = 0xffffffffu;
    for (i = 0; i < bound; i++) {
      uint32_t s = e->voices[i].serial;
      if (s < oldest) { oldest = s; best = i; }
      if (e->voices[i].env.stage == JUNO_ENV_RELEASE && s < oldestRelease) {
        oldestRelease = s;
        bestRelease = i;
      }
    }
    return bestRelease >= 0 ? bestRelease : best;
  }
}

/* Move the complete sound, including its oscillator and any release tail.
 * A DCO voice contains two pointers to itself. Rebind them to the new
 * physical slot after the swap. Only needed when shrinking a poly pool. */
static void swap_slots(JunoEngine *e, int a, int b) {
  JunoVoice *x = &e->voices[a], *y = &e->voices[b];
  JunoVoice tmp = *x;
  *x = *y;
  *y = tmp;
  x->index = a;
  y->index = b;
  x->source = &x->dcoSrc;
  y->source = &y->dcoSrc;
  x->dcoSrc.state = &x->dcoSource;
  y->dcoSrc.state = &y->dcoSource;
}

void juno_engine_promote_structural(JunoEngine *e) {
  int i;
  const int oldPoly = e->polyphony, oldStack = e->unison;
  if (e->polyphonyWanted < 0 && e->unisonWanted < 0) return;
  if (e->polyphonyWanted >= 0) e->polyphony = e->polyphonyWanted;
  if (e->unisonWanted >= 0) e->unison = e->unisonWanted;
  e->polyphonyWanted = e->unisonWanted = -1;

  if (oldStack || e->unison) {
    /* One stack is one key. Its replacement claims the first N slots;
     * when leaving unison, don't keep detuned copies as poly notes. */
    for (i = e->unison; i < JUNO_MAX_VOICES; ++i) {
      if (held(&e->voices[i])) juno_voice_retire(&e->voices[i]);
    }
  } else {
    /* Keep the newest held pitches, not simply the lowest slot numbers.
     * -1 can't match a MIDI key, so pick_voice finds an idle slot, release
     * or oldest held key. The incoming note then uses normal allocation. */
    for (i = e->polyphony; i < oldPoly; ++i) {
      JunoVoice *outside = &e->voices[i];
      if (!held(outside)) continue;
      int slot = pick_voice(e, -1);
      JunoVoice *inside = &e->voices[slot];
      if (!held(inside) || outside->serial > inside->serial) swap_slots(e, slot, i);
      if (held(outside)) juno_voice_retire(outside);
    }
  }
}

void juno_engine_note_on(JunoEngine *e, int note, float vel) {
  int i, count, useUnison, fresh;
  float semis, glideFrom = 0.0f;
  int haveGlide = 0;
  const float glideAmt = (float)e->params[JUNO_GLIDE];

  if (note < 0 || note > 127) return;
  /* A release or a retirement fade keeps the LFO delay running. */
  fresh = !juno_engine_any_active(e);

  /* Capture glide before promotion can retire the most recent key. */
  if (glideAmt >= 0.002f) {
    const JunoVoice *newest = NULL;
    for (i = 0; i < JUNO_MAX_VOICES; ++i) {
      const JunoVoice *v = &e->voices[i];
      if (held(v) && (!newest || v->serial > newest->serial)) newest = v;
    }
    if (newest) { glideFrom = newest->pitch; haveGlide = 1; }
  }

  juno_engine_promote_structural(e);
  e->sustained[note] = 0;
  useUnison = (e->unison > 1);
  count = useUnison ? (e->unison < JUNO_MAX_VOICES ? e->unison : JUNO_MAX_VOICES) : 1;
  semis = (float)e->params[JUNO_UNISON_DETUNE] * 0.5f;

  /* A released stack or a shrink can leave copies of this pitch outside
   * the selected slot(s). Retrigger only this pitch; keep unrelated tails. */
  int first = useUnison ? 0 : pick_voice(e, note);
  for (i = 0; i < JUNO_MAX_VOICES; ++i) {
    JunoVoice *v = &e->voices[i];
    if ((i < first || i >= first + count) && v->active && v->note == note)
      juno_voice_retire(v);
  }

  for (i = 0; i < count; i++) {
    JunoVoice *v = &e->voices[first + i];

    if (!haveGlide && glideAmt >= 0.002f) {
      if (v->active) { glideFrom = (float)v->pitch; haveGlide = 1; }
      else if (e->haveLastPitch) { glideFrom = e->lastPitch; haveGlide = 1; }
    }
    v->unisonDetune = useUnison ? (float)unison_detune_for(i, count, semis) : 0.0f;
    /*  Level compensation, measured rather than assumed: detuned voices beat, so
     *  they do not sum as sqrt(N). 1/N^0.25 tracks the measured behaviour. */
    v->gainTrim = useUnison ? (float)(1.0f / fm_powf((float)count, 0.25f)) : 1.0f;
    juno_voice_start(v, note, vel, e->serial++, haveGlide ? &glideFrom : NULL, useUnison);
  }

  /*  The depth stays where it is while any envelope is still running. */
  if (fresh) e->lfoDelayPhase = 0.0f;

  e->lastPitch = (float)note;
  e->haveLastPitch = 1;
}

void juno_engine_note_off(JunoEngine *e, int note) {
  int i;
  if (note < 0 || note > 127) return;
  /*  A held damper pedal keeps the note down, so the phrase has not ended. */
  if (e->sustainPedal) { e->sustained[note] = 1; return; }
  for (i = 0; i < JUNO_MAX_VOICES; i++) {
    if (e->voices[i].active && e->voices[i].note == note) juno_voice_release(&e->voices[i]);
  }
}

void juno_engine_all_notes_off(JunoEngine *e) {
  int i;
  for (i = 0; i < 128; i++) e->sustained[i] = 0;
  for (i = 0; i < JUNO_MAX_VOICES; i++) {
    if (e->voices[i].active) juno_voice_release(&e->voices[i]);
  }
}

void juno_engine_panic(JunoEngine *e) {
  int i;
  for (i = 0; i < 128; i++) e->sustained[i] = 0;
  for (i = 0; i < JUNO_MAX_VOICES; i++) juno_voice_panic(&e->voices[i]);
  e->lfoPhase = 0.0f;
  e->lfoDelayPhase = 1.0f;
  e->lfo = e->lfoPrev = 0.0f;
  /*  The wheel is a performance control, not patch state: left up, every note
   *  after a panic would still arrive with full vibrato. */
  e->modWheel = 0.0f;
  e->bend = 0.0f;
  e->sustainPedal = 0;
  e->lastPitch = 0.0f;
  e->haveLastPitch = 0;

  /*  The panic does NOT touch a chorus: the engine has none. The strip owns it
   *  and mix_strip_panic() clears the buckets AND the filter/mix state, because
   *  clearing the buffers alone leaves a ~50 ms residual out of the BBD line's
   *  one-pole. Clearing half of it was one of the two M1 bugs; see DESIGN.md. */
}

static void update_control(JunoEngine *e, int len) {
  float rate   = juno_expmap(e->params[JUNO_LFO_RATE],  0.05f, 20.0f);
  float delayT = juno_expmap(e->params[JUNO_LFO_DELAY], 0.002f, 4.0f);
  float ph, tri;

  e->lfoPhase += (float)rate * (float)len / e->sr;
  if (e->lfoPhase >= 1.0f) e->lfoPhase -= 1.0f;
  if (e->lfoDelayPhase < 1.0f) {
    float inc = (float)len / (e->sr * (float)delayT);
    e->lfoDelayPhase = e->lfoDelayPhase + inc;
    if (e->lfoDelayPhase > 1.0f) e->lfoDelayPhase = 1.0f;
  }
  ph = (float)e->lfoPhase;
  tri = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
  e->lfoPrev = e->lfo;
  e->lfo = tri * (float)e->lfoDelayPhase;   /* triangle, delayed */
}

/*  The mono core: voices only. No chorus, no pan, no output stage -- those are
 *  the strip's (mixer.h), because a strip is one audio track and the chorus is
 *  what turns it into a panned pair. Everything that used to follow the voice
 *  sum now happens in mix_strip_render(), in the reference's order. */
int juno_engine_render(JunoEngine *e, float *mono, int n) {
  int v, off;

  if (n <= 0) return JUNO_OK;
  if (n > e->monoCap) return JUNO_ERR;    /* caller contract: allocate once */

  /*  THE BLOCK-SIZE CONTRACT, and it is not a suggestion.
   *
   *  The control rate is one update per JUNO_CTRL (16) frames, and the update is
   *  applied to a whole segment at once. So the audio is a function of WHERE THE
   *  SEGMENT BOUNDARIES FALL, and those can only fall on a 16-frame grid if the
   *  block length is a multiple of 16. A 100-frame block cannot: measured, it
   *  produced 575 control updates over 8192 frames where the clean grid has 512.
   *  Carrying a "frames remaining in this segment" counter across calls does not
   *  help -- the boundaries still miss the grid, they just miss it while being
   *  tracked carefully.
   *
   *  The audible consequence is that two hosts chopping time differently disagree
   *  about the same music: render(128) and render(100) diverged by 2.5e-3, and
   *  per-sample rendering (what an offline renderer or a very small period might
   *  do) by 1.8e-1. Both are "correct" implementations and they do not match.
   *
   *  So refuse it. JUNO_ERR is already the return for a block the buffers cannot
   *  hold, and a caller that ignores it is already ignoring errors. Silently
   *  rendering a slightly different signal is the failure mode worth preventing:
   *  it is invisible, it is untestable from the outside, and it is exactly what
   *  "the DSPs are not in sync" looks like. Every real caller uses a multiple of
   *  16 (128 on the device), so this costs nothing today.
   *
   *  If a caller genuinely needs arbitrary lengths, the honest fix is to buffer
   *  and hand out whole control segments -- not to let the grid drift.         */
  if ((n % JUNO_CTRL) != 0) return JUNO_ERR;

  memset(mono, 0, (size_t)n * sizeof(float));

  /* Restart LFO delay only after silence. Release tails and unfinished
   * replacement fades still sound, even if no key is held. */

  for (off = 0; off < n; off += JUNO_CTRL) {
    int len = (n - off) < JUNO_CTRL ? (n - off) : JUNO_CTRL;
    update_control(e, len);
    for (v = 0; v < JUNO_MAX_VOICES; v++) {
      /* A fading sample is audible but does not occupy a key slot. */
      if (e->voices[v].active || e->voices[v].fadeLeft) {
#ifdef JULIE46_DEVICE
        PLAT_FAR(juno_voice_render)(&e->voices[v], e->params, mono + off, len,
                          e->lfoPrev, e->lfo, e->bend, e->modWheel,
                          e->params[JUNO_VEL_AMOUNT],
                          e->params[JUNO_VEL_TO_ENV]);
#else
        juno_voice_render(&e->voices[v], e->params, mono + off, len,
                          e->lfoPrev, e->lfo, e->bend, e->modWheel,
                          e->params[JUNO_VEL_AMOUNT],
                          e->params[JUNO_VEL_TO_ENV]);
#endif
      }
    }
  }
  return JUNO_OK;
}

/*  The identical pair: what the reference's chorus sees when no pan is applied.
 *  A strip feeds its chorus with this, so that the chorus, the pan and the
 *  output stage land in exactly the reference's order and the goldens stay
 *  bit-identical instead of within tolerance. */
int juno_engine_render_stereo(JunoEngine *e, float *outL, float *outR, int n) {
  int r = juno_engine_render(e, e->mono, n);
  if (r != JUNO_OK) return r;
  if (outL != e->mono) memcpy(outL, e->mono, (size_t)n * sizeof(float));
  if (outR != e->mono) memcpy(outR, e->mono, (size_t)n * sizeof(float));
  return JUNO_OK;
}

int juno_engine_width(const JunoEngine *e) {
  return ((int)e->params[JUNO_CHORUS]) != 0 ? 2 : 1;
}
