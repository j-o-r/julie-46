/* juno_source.c — DCO implementation of the source interface.
 *
 * The conversion from `semi` to the DCO's phase increment lives here rather than
 * in the voice, which is the point: the voice is source-agnostic, and the pitch
 * rule for each source is written once, next to that source.
 */
#include <math.h>
#include "juno_source.h"
#include "juno.h"

void juno_dco_source_init(JunoDcoSource *s, JunoDco *existing) {
  if (existing) {
    s->dco = *existing;
  } else {
    juno_dco_init(&s->dco, 0);
  }
  /*  44.1 kHz is the usual device / golden rate (see docs/CPU-BUDGET.md), so it
   *  is a reasonable default -- but a host that is not at 44.1 kHz MUST call
   *  set_rate(), because this seam converts semitones to phase-per-sample and a
   *  wrong rate here is a wrong pitch. It used to be impossible to change.    */
  s->sr = 44100.0f;
}

/*  The rate comes from the HOST, not from a literal.
 *
 *  It used to be hardcoded at 44100 here while everything else took the caller's
 *  sample rate, so a host running at 48 kHz got a seam that played 8.8% flat --
 *  a semitone and a half out at the top of the keyboard -- and no test could see
 *  it because this path is not the one the goldens render through. The default
 *  argument stays 44.1 kHz so existing callers are untouched.                */
void juno_dco_source_init_sr(JunoDcoSource *s, JunoDco *existing, float sr) {
  juno_dco_source_init(s, existing);
  juno_dco_source_set_rate(s, sr);
}

static void dco_source_render(JunoSrc *self, float *out, int n, const JunoSourceCtl *ctl) {
  JunoDcoSource *s = (JunoDcoSource *)self->state;   /* self is the JunoSrc */
  int i;
  for (i = 0; i < n; i++) {
    /* The DCO's own pitch rule: semitones -> phase per sample. */
    juno_s hz = JUNO_SC(440.0f) * JUNO_POW(JUNO_SC(2.0f),
                ((juno_s)ctl[i].semi - JUNO_SC(69.0f)) / JUNO_SC(12.0f));
    float dt = juno_clampf((float)(hz / (juno_s)s->sr), 1e-7f, 0.49f);
    out[i] = juno_dco_next(&s->dco, dt, ctl[i].lfo, ctl[i].pwmDepth);
  }
}

/* Sample rate belongs to the source, because the semitones -> rate rule needs
   it. Set it before rendering; the voice does not know or care. */
void juno_dco_source_set_rate(JunoDcoSource *s, float sr) {
  /*  A zero or negative rate divides by zero in dco_source_render(), and a rate
   *  of NaN poisons the phase for the life of the voice. Keep the old value. */
  if (sr > 0.0f && sr == sr) s->sr = sr;
}

/*  Note-on. The DCO has exactly one piece of start state: the phase, and only
 *  when the voice is stacking in unison (the reference zeroes it there so the
 *  copies do not beat). A free-running voice keeps its phase, which is what
 *  gives six held notes their deterministic spread.
 *
 *  `note`, `vel` and `initial` are unused: a DCO does not care. They are in the
 *  signature for the sampler, which picks a zone and a read position from them. */
static void dco_source_start(JunoSrc *self, int note, float vel,
                             const JunoSourceCtl *initial, int alignPhase) {
  JunoDcoSource *s = (JunoDcoSource *)self->state;
  (void)note; (void)vel; (void)initial;
  if (alignPhase) { s->dco.phase = 0; s->dco.subPhase = 0; }
}

JunoSrc juno_dco_source_make(JunoDcoSource *s) {
  JunoSrc src;
  src.state  = s;
  src.render = dco_source_render;
  src.start  = dco_source_start;
  return src;
}
