/* P2.7 — a frozen buffer must not replay an old note on re-enable.
 *
 * Bypassing a strip's FX or disabling the strip used to stop advancing that
 * strip's delay line and chorus, so both kept their contents. Re-enabling then
 * played the old note again. The shared room is deliberately exempt: it drains
 * on its own counter, and one strip turning off must not clear the other's
 * reflections.
 *
 * Every case renders at device sizes through the app ABI, and confirms the
 * output is silent while the effect is off before it re-enables. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "synth/engine.h"
#include "juno_abi.h"
#include "juno_state.h"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

#define SILENCE 1e-6f    /* -120 dBFS: below any residue we expect after a clear */

/* Peak of |L| and |R| over a window, and the largest adjacent-sample step.
 * Both accumulate across blocks, which is the whole point: an old note replays
 * on the FIRST block after re-enable, not on the last one. */
static float peakRun(int n) {
  float p = 0;
  for (int b = 0; b < n; ++b) {
    if (juno_abi_render(APP_BLOCK)) exit(2);
    const float *l = juno_abi_out_l(), *r = juno_abi_out_r();
    for (int i = 0; i < APP_BLOCK; ++i) {
      if (fabsf(l[i]) > p) p = fabsf(l[i]);
      if (fabsf(r[i]) > p) p = fabsf(r[i]);
    }
  }
  return p;
}

static float stepRun(int n) {
  static float prev;
  float worst = 0;
  for (int b = 0; b < n; ++b) {
    if (juno_abi_render(APP_BLOCK)) exit(2);
    const float *l = juno_abi_out_l(), *r = juno_abi_out_r();
    for (int i = 0; i < APP_BLOCK; ++i) {
      float x = 0.5f * (l[i] + r[i]);
      float d = fabsf(x - prev);
      if (d > worst) worst = d;
      prev = x;
    }
  }
  return worst;
}

/* Peak of one single block: "is it silent right now". */
static float now(void) { return peakRun(1); }

static void start(void) {
  if (juno_abi_init_budget(APP_SR, APP_SYNTH_TRACKS, APP_BLOCK, APP_DELAY_MAX_S, 0, 1)) exit(2);
  juno_abi_set_param(0, JUNO_ATTACK, 0);
  juno_abi_set_param(0, JUNO_SUSTAIN, 1);
  juno_abi_set_param(0, JUNO_RELEASE, 0);     /* short release: no tail of our own to confuse this */
  juno_abi_set_strip_enabled(0, 1);
  juno_abi_set_strip_enabled(1, 0);
}

/* Excite the strip and stop with a short release, so the voice is gone within
 * a few blocks but the effects still hold what it put in. */
static float excite(void) {
  juno_abi_set_param(0, JUNO_RELEASE, 0);
  juno_abi_note_on(1, 60, 1);
  float hot = peakRun(40);
  juno_abi_note_off(1, 60);
  peakRun(12);
  return hot;
}

/* A. Bypassing the delay freezes its line. */
static void delay_bypass(void) {
  start();
  juno_abi_set_param(0, JUNO_DELAY, 1);
  juno_abi_set_param(0, JUNO_DELAY_FB, 0.95f);
  juno_abi_set_param(0, JUNO_DELAY_TIME, 1);
  juno_abi_set_param(0, JUNO_CHORUS, 0);
  float hot = excite();
  CHECK(hot > 0.05f);                        /* there was something to freeze */

  juno_abi_set_param(0, JUNO_DELAY, 0);      /* bypass */
  peakRun(300);                              /* let the 20 ms mix ramp settle */
  peakRun(2000);                             /* ~5.8 s: a live 0.95 tail would still ring */
  CHECK(now() < SILENCE);                    /* silent at the moment we re-enable */

  juno_abi_set_param(0, JUNO_DELAY, 1);      /* re-enable, no new note */
  float stale = peakRun(300);
  printf("  delay bypass:   excited %.6f  stale on re-enable %.9f\n", hot, stale);
  CHECK(stale < SILENCE);
}

/* B. Disabling the strip freezes the delay and the chorus. */
static void strip_disable(void) {
  start();
  juno_abi_set_param(0, JUNO_DELAY, 1);
  juno_abi_set_param(0, JUNO_DELAY_FB, 0.95f);
  juno_abi_set_param(0, JUNO_DELAY_TIME, 1);
  juno_abi_set_param(0, JUNO_CHORUS, 1);
  float hot = excite();
  CHECK(hot > 0.05f);

  juno_abi_set_strip_enabled(0, 0);
  peakRun(200);
  peakRun(2000);
  CHECK(now() < SILENCE);

  juno_abi_set_strip_enabled(0, 1);
  float stale = peakRun(300);
  printf("  strip disable:  excited %.6f  stale on re-enable %.9f\n", hot, stale);
  CHECK(stale < SILENCE);
}

/* C. Chorus alone, delay bypassed, must not replay either. */
static void chorus_disable(void) {
  start();
  juno_abi_set_param(0, JUNO_DELAY, 0);
  juno_abi_set_param(0, JUNO_CHORUS, 1);
  float hot = excite();
  CHECK(hot > 0.05f);

  juno_abi_set_strip_enabled(0, 0);
  peakRun(200);
  peakRun(2000);
  CHECK(now() < SILENCE);

  juno_abi_set_strip_enabled(0, 1);
  float stale = peakRun(300);
  printf("  chorus only:    excited %.6f  stale on re-enable %.9f\n", hot, stale);
  CHECK(stale < SILENCE);
}

/* D. The shared room is NOT one strip's private buffer: track 2's reflections
 *    must survive track 1 being disabled. This is what the fix must not break. */
static void room_survives(void) {
  start();
  juno_abi_set_strip_enabled(1, 1);
  juno_abi_set_master_field(JUNO_MASTER_REV_DECAY, 1.0f);
  juno_abi_set_master_field(JUNO_MASTER_REV_RETURN, 1.0f);
  juno_abi_set_midi_channel(1, 2);           /* track 2 listens on channel 2 */
  juno_abi_set_param(1, JUNO_ATTACK, 0);
  juno_abi_set_param(1, JUNO_SUSTAIN, 1);
  juno_abi_set_param(1, JUNO_RELEASE, 0);
  juno_abi_set_param(1, JUNO_REVERB, 1);
  juno_abi_set_param(0, JUNO_REVERB, 0);
  juno_abi_note_on(2, 55, 1);
  peakRun(60);
  juno_abi_note_off(2, 55);

  juno_abi_set_strip_enabled(0, 0);          /* the OTHER strip goes off */
  float tail = peakRun(60);
  printf("  room after the other strip was disabled: peak %.6f\n", tail);
  CHECK(tail > 1e-4f);                       /* track 2's reflections still there */
}

/* E. Rapid toggling on a held note must not step more than the signal itself. */
static void toggles(void) {
  start();
  juno_abi_set_param(0, JUNO_DELAY, 1);
  juno_abi_set_param(0, JUNO_DELAY_FB, 0.6f);
  juno_abi_set_param(0, JUNO_CHORUS, 1);
  juno_abi_note_on(1, 60, 1);
  peakRun(40);
  float steady = stepRun(20);
  CHECK(steady > 0);
  float worst = 0;
  for (int k = 0; k < 6; ++k) {
    juno_abi_set_param(0, JUNO_DELAY, (k % 2) ? 1.0f : 0.0f);
    juno_abi_set_strip_enabled(0, k % 2);
    float s = stepRun(12);
    if (s > worst) worst = s;
  }
  printf("  rapid toggles:  steady step %.6f  worst toggle step %.6f\n", steady, worst);
  CHECK(worst < 4.0f * steady + 1e-4f);
}

/* F. A cleared strip sounds like a fresh one: a new note is not attenuated or
 *    coloured by the old contents. */
static void new_note_after_clear(void) {
  float fresh;
  start();
  juno_abi_set_param(0, JUNO_DELAY, 1);
  juno_abi_set_param(0, JUNO_DELAY_TIME, 1);
  juno_abi_note_on(1, 60, 1);
  fresh = peakRun(40);
  juno_abi_note_off(1, 60);

  start();                                   /* second time through the same patch */
  juno_abi_set_param(0, JUNO_DELAY, 1);
  juno_abi_set_param(0, JUNO_DELAY_TIME, 1);
  juno_abi_set_param(0, JUNO_DELAY_FB, 0.95f);
  juno_abi_note_on(1, 60, 1);
  peakRun(40);
  juno_abi_note_off(1, 60);
  peakRun(40);
  juno_abi_set_param(0, JUNO_DELAY, 0);
  peakRun(300);
  peakRun(2000);                             /* frozen while bypassed */
  juno_abi_set_param(0, JUNO_DELAY_FB, 0);
  juno_abi_set_param(0, JUNO_DELAY, 1);
  peakRun(300);                              /* re-enabled and empty */
  juno_abi_note_on(1, 60, 1);
  float again = peakRun(40);
  printf("  new note:       fresh %.6f  after a cleared line %.6f\n", fresh, again);
  CHECK(fabsf(again - fresh) < 0.2f * fresh);
}

/* G. Panic still clears everything, including a line a bypass had frozen. */
static void panic_clears(void) {
  start();
  juno_abi_set_param(0, JUNO_DELAY, 1);
  juno_abi_set_param(0, JUNO_DELAY_FB, 0.95f);
  juno_abi_set_param(0, JUNO_DELAY_TIME, 1);
  excite();
  juno_abi_set_param(0, JUNO_DELAY, 0);
  peakRun(300);
  juno_abi_panic();
  juno_abi_set_param(0, JUNO_DELAY, 1);
  float p = peakRun(200);
  printf("  panic:          peak after re-enable %.9f\n", p);
  CHECK(p < SILENCE);
}

int main(void) {
  puts("P2.7 frozen FX buffers");
  delay_bypass();
  strip_disable();
  chorus_disable();
  room_survives();
  toggles();
  new_note_after_clear();
  panic_clears();
  juno_abi_shutdown();
  printf("P2 failures: %d\n", failures);
  return failures ? 1 : 0;
}
