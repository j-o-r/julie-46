/* juno_seam.h — the oscillator seam, and nothing else.
 *
 * This lives on its own so that juno.h and juno_sample.h can both see it
 * WITHOUT seeing each other. They did once, and the include cycle it created
 * is the second time this interface has been made to fit its neighbours rather
 * than the neighbours being made to fit it.
 *
 * A voice does not know what is feeding it. It computes ONE pitch value per
 * sample and hands it to whatever source is attached:
 *
 *      DCO:      dt  = 440 * 2^((semi-69)/12) / sr          (phase per sample)
 *      SAMPLER:  inc = 2^((semi-root)/12) * (sampleRate/sr)  (frames per sample)
 *
 * A sampler inherits glide, bend, vibrato, the pitch envelope and key-follow
 * for free, and cannot
 * get the pitch rule wrong because it never sees `dt`. Passing `dt` to a
 * sampler double-counts pitch and produces silence -- the trap that
 * poc/sampler-feasibility.js was written to catch.
 */
#ifndef JUNO_SEAM_H
#define JUNO_SEAM_H

/* What the voice gives a source, once per sample. */
typedef struct {
  float semi;       /* pitch in semitones: glide, bend, LFO and the pitch envelope */
  float lfo;        /* -1..1, for pulse-width modulation */
  float pwmDepth;   /* 0..1 */
} JunoSourceCtl;

/*  Call render through juno_src_render(), never through the slot.
 *
 *  The slot's first argument is the JunoSrc, while `state` is what the
 *  implementation wants. Calling      src.render(src.state, out, n, ctl)
 *  is the obvious mistake and it segfaults, because state is not a JunoSrc.
 *  The inline wrapper takes the ambiguity away: implementations are reached
 *  through juno_src_render() and nothing else touches the slot.            */
typedef struct JunoSrc {
  void *state;
  void (*render)(struct JunoSrc *self, float *out, int n, const JunoSourceCtl *ctl);

  /*  Note-on. Optional: a source that has no start state (the DCO is close)
   *  leaves this NULL and the voice simply skips it.
   *
   *  `alignPhase` is the voice's existing rule -- true when the voice is
   *  stacking in unison, so the copies are phase-aligned and do not beat.
   *  A source reads it as "start from the beginning": the DCO zeroes its
   *  phase, a sampler sets its read position to 0. When it is false the
   *  source runs free, which is what a stolen voice must do for a one-shot
   *  to retrigger rather than jump mid-sample.
   *
   *  `note` and `vel` are here because a multisampled source (or SF2) picks
   *  its ZONE at note-on, from the note and velocity. Resolving that once
   *  per note is the whole reason this slot exists: the render path then
   *  reads whatever was chosen and needs no branch.
   *
   *  `initial` is the ctl for this sample, so a source that wants to start at
   *  a particular pitch can -- the DCO does not, a sampler may.             */
  void (*start)(struct JunoSrc *self, int note, float vel,
                const JunoSourceCtl *initial, int alignPhase);
} JunoSrc;

static inline void juno_src_render(const JunoSrc *src, float *out, int n,
                                   const JunoSourceCtl *ctl) {
  src->render((struct JunoSrc *)src, out, n, ctl);
}

/*  Same rule as juno_src_render(): go through this, and NULL means "no-op",
 *  so the voice never has to test the slot itself.                          */
static inline void juno_src_start(const JunoSrc *src, int note, float vel,
                                  const JunoSourceCtl *initial, int alignPhase) {
  if (src->start) src->start((struct JunoSrc *)src, note, vel, initial, alignPhase);
}

#endif /* JUNO_SEAM_H */
