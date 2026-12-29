/* juno_source.h — the oscillator seam.
 *
 * Why this file exists before the sampler does: the whole point of the port's
 * structure is that a voice does not know what is feeding it. The voice computes
 * ONE pitch value per sample (`semi`, in semitones, after glide, bend, LFO and
 * the pitch envelope) and
 * hands it to whatever source is attached:
 *
 *      DCO:      dt  = 440 * 2^((semi-69)/12) / sr          (phase per sample)
 *      SAMPLER:  inc = 2^((semi-root)/12) * (sampleRate/sr)  (frames per sample)
 *
 * A sampler therefore inherits glide, bend, vibrato, the pitch envelope and
 * key-follow for free, and
 * cannot get the pitch rule wrong because it never sees `dt`. Passing `dt` to a
 * sampler double-counts pitch and produces silence — the trap that
 * poc/sampler-feasibility.js was written to catch.
 *
 * DCO and sampler both exist behind the same call (`juno_sample.*`); the voice
 * stays source-agnostic. Device/app sample loading is still milestone M4 in
 * docs/DESIGN.md — that is not a missing DSP source.
 */
#ifndef JUNO_SOURCE_H
#define JUNO_SOURCE_H

#include "juno.h"

/*  THE INTERFACE IS IN juno.h.
 *
 *  This file used to declare `JunoSrc` and `JunoSourceCtl` itself, while
 *  juno.h declared a second, incompatible `Osc`. Two definitions of one seam,
 *  neither of them used by the voice, which is exactly why they were allowed
 *  to diverge. The definitions now live in juno.h, so the voice needs no
 *  source header to be declared. What remains here is the DCO adapter.
 */

/* --- DCO adapter: the M1 source, behind the seam ------------------------- */

void juno_dco_source_init(JunoDcoSource *s, JunoDco *existing);

/*  Same, with the host's sample rate. A DCO is a rate: the seam converts semitones
 *  to phase-per-sample, so a wrong sr here is a wrong pitch. Use this one in a host
 *  that is not at 44.1 kHz. */
void juno_dco_source_init_sr(JunoDcoSource *s, JunoDco *existing, float sr);
void juno_dco_source_set_rate(JunoDcoSource *s, float sr);

/* Builds a JunoSrc that renders through `s`. Store the result in the voice. */
JunoSrc juno_dco_source_make(JunoDcoSource *s);

/* The DCO seam's render. The voice's RAM loop calls this directly: a call
 * through `JunoSrc.render` is a pointer the RAM-code check cannot follow. */
void juno_dco_source_render(JunoSrc *self, float *out, int n, const JunoSourceCtl *ctl);

#endif /* JUNO_SOURCE_H */
