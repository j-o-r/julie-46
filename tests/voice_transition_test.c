/* Dry mono engine, before any strip or bus processing. Events are on the
 * 16-frame control grid. Each trial has an uninterrupted reference and
 * a hard restart with the same oscillator phases and new envelope. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "synth/engine.h"
#include "factory.h"
#include "juno.h"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

enum { POLY, HELD, RELEASED, MONO, STACK, BASS };
enum { OLD = 36, NEW = 43, HANDOFF = 128, WINDOW = 2 * HANDOFF };
static const char *const name[] = {"poly steal", "held repeat", "tail repeat", "mono", "unison 6"};

static void start(JunoEngine *e, int mode) {
  if (juno_engine_init(e, APP_SR, APP_BLOCK) != JUNO_OK) exit(2);
  if (mode == BASS) {
    float p[JUNO_NPARAMS];
    factory_params(0, p);
    for (int k = 0; k < JUNO_NPARAMS; ++k) juno_engine_set_param(e, k, p[k]);
  } else {
    juno_engine_set_param(e, JUNO_SAW, 0);
    juno_engine_set_param(e, JUNO_PULSE, 0);
    juno_engine_set_param(e, JUNO_SUB, 0);
    juno_engine_set_param(e, JUNO_SINE, 1);
    juno_engine_set_param(e, JUNO_LFO_TO_VCF, 0);
    juno_engine_set_param(e, JUNO_ATTACK, 0);
    juno_engine_set_param(e, JUNO_SUSTAIN, 1);
    juno_engine_set_param(e, JUNO_RELEASE, 0.76f);
    juno_engine_set_param(e, JUNO_VEL_AMOUNT, 1);
    juno_engine_set_param(e, JUNO_MW_VCA, 0.8f);
    e->modWheel = 0.6f;
    if (mode == MONO) juno_engine_set_param(e, JUNO_POLYPHONY, 0);
    if (mode == STACK) juno_engine_set_param(e, JUNO_UNISON, 5);
  }
  juno_engine_note_on(e, OLD, 0.75f);
  if (mode == POLY) {
    /* Fill the pool; quieter younger keys must not become victims. */
    for (int k = 1; k <= 3; ++k) juno_engine_note_on(e, OLD+k, JUNO_VELOCITY_MIN);
  }
}

static int count(const JunoEngine *e, int key) {
  int n = 0;
  for (int i = 0; i < JUNO_MAX_VOICES; ++i)
    if (e->voices[i].active && (key < 0 || e->voices[i].note == key)) ++n;
  return n;
}

static void render(JunoEngine *e, float *x, int n) {
  while (n) {
    int len = n > APP_BLOCK ? APP_BLOCK : n;
    if (juno_engine_render(e, x, len) != JUNO_OK) exit(2);
    x += len;
    n -= len;
  }
}

/* Find both polarities and a near-zero boundary from the rendered sound,
 * not oscillator phase: the filters shift it. Repeat the same pre-roll. */
static float prepare(JunoEngine *e, int mode, int at) {
  float x[JUNO_CTRL];
  start(e, mode);
  for (int i = 0; i < at; i += JUNO_CTRL) {
    if (mode == RELEASED && i == 2048) juno_engine_note_off(e, OLD);
    render(e, x, JUNO_CTRL);
  }
  return x[JUNO_CTRL-1];
}

static int boundary(int mode, int sign) {
  JunoEngine e;
  float x[JUNO_CTRL], best = -100;
  int at = 0;
  prepare(&e, mode, 4096);
  for (int i = 4096; i < 8192; i += JUNO_CTRL) {
    render(&e, x, JUNO_CTRL);
    float last = x[JUNO_CTRL-1];
    float score = sign ? (float)sign * last : -fabsf(last);
    if (score > best) { best = score; at = i + JUNO_CTRL; }
  }
  juno_engine_free(&e);
  return at;
}

static float peak_step(float prev, const float *x) {
  float peak = 0;
  for (int i = 0; i < WINDOW; ++i) {
    CHECK(isfinite(x[i]));
    peak = fmaxf(peak, fabsf(x[i] - prev));
    prev = x[i];
  }
  return peak;
}

static void trial(int mode, int sign, int slow) {
  JunoEngine test, held, hard;
  float x[WINDOW], ref[WINDOW], raw[WINDOW];
  int at = boundary(mode, sign);
  int key = (mode == HELD || mode == RELEASED) ? OLD : NEW;
  int stack = mode == STACK ? 6 : mode == BASS ? 2 : 1;
  float prev = prepare(&test, mode, at);
  prepare(&held, mode, at);
  prepare(&hard, mode, at);
  if (mode == RELEASED) CHECK(test.voices[0].env.stage == JUNO_ENV_RELEASE);
  if (slow) {
    juno_engine_set_param(&test, JUNO_ATTACK, 0.74f);
    juno_engine_set_param(&hard, JUNO_ATTACK, 0.74f);
  }
  for (int i = 0; i < stack; ++i) juno_voice_panic(&hard.voices[i]);
  juno_engine_note_on(&hard, key, 0.55f);
  juno_engine_note_on(&test, key, 0.55f);
  /* The artificial panic makes a single-note reference look fresh.
   * Match the retrigger's running LFO delay before comparing samples. */
  hard.lfoDelayPhase = test.lfoDelayPhase;
  CHECK(count(&test, key) == stack && count(&test, -1) == (mode == POLY ? 4 : stack));
  if (key != OLD) CHECK(count(&test, OLD) == 0);
  if (mode == POLY) {
    for (int k = 1; k <= 3; ++k) CHECK(count(&test, OLD+k) == 1);
    juno_engine_note_off(&test, OLD); /* late note-off for the victim */
  }
  CHECK(test.voices[0].env.stage == JUNO_ENV_ATTACK);
  render(&test, x, JUNO_CTRL);
  CHECK(test.voices[0].env.level > 0);
  render(&test, x + JUNO_CTRL, WINDOW - JUNO_CTRL);
  render(&held, ref, WINDOW);
  render(&hard, raw, WINDOW);
  float jump = fabsf(x[0] - prev), peak = peak_step(prev, x);
  float normal = peak_step(prev, ref), cut = fabsf(raw[0] - prev);
  float end = fabsf(x[HANDOFF] - x[HANDOFF-1]);
  printf("%-12s %2d %-4s %5d  %+.6f  %.6f  %.6f  %.6f  %.6f  %.6f\n",
         mode == BASS ? factory_name(0) : name[mode], sign, slow ? "slow" : "fast",
         at, prev, cut, jump, peak, normal, end);
  /* The other three voices in a full pool still advance naturally. */
  CHECK(jump < 0.001f + 2 * fabsf(ref[0] - prev));
  if (sign) {
    CHECK(cut > 0.02f && jump < 0.10f * cut);
    CHECK(peak < 0.30f * cut);
  } else {
    CHECK(fabsf(prev) < 2.0f * normal && peak < 0.025f);
  }
  /* No delayed attack, residual offset, or second click at the handoff. */
  CHECK(end <= fabsf(raw[HANDOFF] - raw[HANDOFF-1]) + 0.0003f);
  CHECK(!memcmp(x + HANDOFF, raw + HANDOFF, HANDOFF * sizeof(float)));
  juno_engine_note_off(&test, key);
  for (int i = 0; i < stack; ++i) CHECK(test.voices[i].env.stage == JUNO_ENV_RELEASE);
  juno_engine_free(&test);
  juno_engine_free(&held);
  juno_engine_free(&hard);
}

static void repeated(void) {
  JunoEngine e;
  float x[WINDOW];
  float prev = prepare(&e, MONO, boundary(MONO, 1));
  for (int n = 0; n < 24; ++n) {
    int key = n % 2 ? OLD : NEW;
    juno_engine_note_on(&e, key, 1);
    if (!n) juno_engine_note_on(&e, key, 1); /* no intervening audio */
    render(&e, x, JUNO_CTRL);
    CHECK(count(&e, key) == 1 && count(&e, -1) == 1);
    CHECK(fabsf(x[0]-prev) < 0.001f && fabsf(x[JUNO_CTRL-1]) < 0.5f);
    prev = x[JUNO_CTRL-1];
  }
  juno_engine_panic(&e);
  CHECK(!juno_engine_any_active(&e));
  render(&e, x, WINDOW);
  for (int i = 0; i < WINDOW; ++i) CHECK(x[i] == 0);
  juno_engine_free(&e);

  /* A replacement with an immediate note-off can reach IDLE on tick one.
   * The old contribution must still taper, not drop at the next control tick. */
  prev = prepare(&e, MONO, boundary(MONO, -1));
  juno_engine_note_on(&e, NEW, 1);
  juno_engine_note_off(&e, NEW);
  render(&e, x, WINDOW);
  CHECK(peak_step(prev, x) < 0.025f && !juno_engine_any_active(&e));
  CHECK(x[0] == prev && x[JUNO_CTRL] < 0 && x[JUNO_CTRL] > prev);
  for (int i = HANDOFF; i < WINDOW; ++i) CHECK(x[i] == 0);
  juno_engine_free(&e);

  /* A silent replacement is not a held key. Its unfinished fade must be
   * reusable and panic must clear even a fade with no active envelope. */
  prepare(&e, MONO, boundary(MONO, 1));
  juno_engine_note_on(&e, NEW, 1);
  juno_engine_note_off(&e, NEW);
  render(&e, x, JUNO_CTRL);
  CHECK(!juno_engine_pool_is_busy(&e) && juno_engine_any_active(&e));
  prev = x[JUNO_CTRL-1];
  juno_engine_note_on(&e, OLD, 1);
  juno_engine_note_off(&e, OLD);
  render(&e, x, JUNO_CTRL);
  CHECK(prev > 0 && x[0] == prev);
  juno_engine_panic(&e);
  CHECK(!juno_engine_any_active(&e));
  render(&e, x, WINDOW);
  for (int i = 0; i < WINDOW; ++i) CHECK(x[i] == 0);
  juno_engine_free(&e);
}

int main(void) {
  puts("case         +/- rate frame   previous  hardJump  jump      maxStep   heldMax   endStep");
  for (int mode = POLY; mode <= STACK; ++mode) {
    for (int sign = -1; sign <= 1; ++sign) trial(mode, sign, 0);
    trial(mode, 1, 1);
  }
  trial(BASS, 1, 0);
  repeated();
  printf("Transition failures: %d\n", failures);
  return failures != 0;
}
