/* Regression tests for the two-strip device budget. Only the host oracle
 * and optional --stress measurements use wider arithmetic. */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "synth/engine.h"
#include "factory.h"
#include "mixer.h"

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
  printf("FAIL line %d: %s\n", __LINE__, #expr); failures++; \
} } while (0)

static void init(Mixer *m) {
  if (mixer_init_budget(m, APP_SR, APP_SYNTH_TRACKS, APP_BLOCK, APP_DELAY_MAX_S, 0, 1) != JUNO_OK)
    exit(2);
}

static void blocks(Mixer *m, int n) {
  float l[APP_BLOCK], r[APP_BLOCK];
  while (n-- > 0) CHECK(mixer_render(m, l, r, APP_BLOCK) == JUNO_OK);
}

/* Count physical slots, including any outside the four-key pool. */
static int count(const JunoEngine *e, int key) {
  int n = 0;
  for (int i = 0; i < JUNO_MAX_VOICES; ++i)
    if (e->voices[i].active && (key < 0 || e->voices[i].note == key)) ++n;
  return n;
}

static void tails(Mixer *m, int ch) {
  JunoEngine *e = &m->strips[ch - 1].engine;
  JunoEngine *other = &m->strips[2 - ch].engine;
  JunoVoice *v = &e->voices[0];
  mixer_panic(m);
  juno_engine_set_param(e, JUNO_ATTACK, 0.0f);
  juno_engine_set_param(e, JUNO_SUSTAIN, 1.0f);
  juno_engine_set_param(e, JUNO_RELEASE, 0.76f);
  juno_engine_set_param(e, JUNO_LFO_DELAY, 1.0f);
  mixer_note_on(m, ch, 60, 1.0f);
  blocks(m, 100);
  CHECK(v->env.stage == JUNO_ENV_DECAY && v->env.level == 1.0f);
  mixer_note_off(m, ch, 60);
  blocks(m, 43);
  JunoVoice old = *v;
  float phase = e->lfoDelayPhase;
  mixer_note_on(m, ch, 64, 1.0f);
  printf("track %d: 60 before/after 64: %.7f / %.7f, active %d\n",
         ch, old.env.level, v->env.level, count(e, -1));
  CHECK(old.env.level > 0.92f && old.env.level < 0.94f);
  CHECK(count(e, -1) == 2 && count(e, 64) == 1 && count(other, -1) == 0);
  CHECK(v->note == 60 && v->env.stage == JUNO_ENV_RELEASE && v->env.level == old.env.level);
  CHECK(v->hpState == old.hpState && memcmp(old.y, v->y, sizeof old.y) == 0);
  CHECK(phase > 0 && phase < 1 && e->lfoDelayPhase == phase);
  blocks(m, 1);
  CHECK(e->lfoDelayPhase > phase);
  juno_engine_set_param(e, JUNO_RELEASE, 0.0f);
  mixer_note_off(m, ch, 64);
  blocks(m, 20);
  CHECK(!juno_engine_any_active(e) && juno_env_is_idle(&v->env));
  mixer_note_on(m, ch, 60, 1.0f);
  CHECK(e->lfoDelayPhase == 0);
  blocks(m, 1);
  mixer_note_off(m, ch, 60);
  CHECK(v->active && v->env.stage == JUNO_ENV_RELEASE);
  mixer_panic(m);
  CHECK(!v->active && !juno_engine_any_active(e) && v->env.level == 0);
}

static void allocation(Mixer *m) {
  const int keys[] = {60, 64, 67, 71};
  JunoEngine *e = &m->strips[0].engine;
  JunoVoice *v = e->voices;
  juno_engine_set_param(e, JUNO_RELEASE, 0.76f);
  for (int i = 0; i < 3; i++) juno_engine_note_on(e, keys[i], 1);
  blocks(m, 32);
  juno_engine_all_notes_off(e);
  juno_engine_note_on(e, 71, 1);
  CHECK(count(e, -1) == 4 && count(e, 71) == 1);
  for (int i = 0; i < 3; i++) CHECK(v[i].note == keys[i] && v[i].env.stage == JUNO_ENV_RELEASE);
  juno_engine_note_on(e, 64, 1); /* same pitch in release, then held */
  juno_engine_note_on(e, 64, 1);
  CHECK(count(e, 64) == 1 && v[1].note == 64 && v[1].env.stage == JUNO_ENV_ATTACK);
  juno_engine_note_on(e, 74, 1); /* oldest release by serial, not quiet attack */
  CHECK(count(e, -1) == 4 && count(e, 60) == 0 && count(e, 67) == 1 && count(e, 74) == 1);

  for (int release = 0; release <= 1; release++) {
    mixer_panic(m);
    for (int i = 0; i < 4; i++) juno_engine_note_on(e, keys[i], 1);
    blocks(m, 32);
    if (release) juno_engine_note_off(e, 67);
    juno_engine_note_on(e, 74, 1);
    int victim = release ? 2 : 0;
    juno_engine_note_off(e, keys[victim]);
    for (int i = 0; i < 4; i++) CHECK(count(e, keys[i]) == (i != victim));
    CHECK(count(e, -1) == 4 && v[victim].note == 74 && v[victim].env.stage == JUNO_ENV_ATTACK);
  }
  mixer_panic(m);
  juno_engine_set_param(e, JUNO_POLYPHONY, 0);
  juno_engine_set_param(e, JUNO_GLIDE, 0.5f);
  juno_engine_note_on(e, 60, 1);
  blocks(m, 4);
  juno_engine_note_off(e, 60);
  juno_engine_note_on(e, 72, 1);
  CHECK(count(e, -1) == 1 && v[0].pitch == 60 && v[0].targetPitch == 72);
  blocks(m, 1);
  CHECK(v[0].pitch > 60 && v[0].pitch < 72);
  mixer_panic(m);
  juno_engine_set_param(e, JUNO_UNISON, 5);
  juno_engine_note_on(e, 60, 1);
  blocks(m, 4);
  juno_engine_note_off(e, 60);
  juno_engine_note_on(e, 64, 1);
  CHECK(count(e, 64) == 6 && count(e, 60) == 0);
  mixer_panic(m);
}

/* Compare the trajectory before the existing snap points with exp() at
 * the mapped time constant. Allow 2e-5 amplitude error and 0.1% timing
 * (plus two ticks for endpoint quantization). Stop even if a stage stalls. */
static void segment(JunoEnv *env, int stage, double seconds, float target) {
  const double tau = APP_SR * seconds;
  const double start = env->level;
  const double delta = fabs(start - target);
  const double threshold = stage == JUNO_ENV_ATTACK ? 0.0005 :
                           stage == JUNO_ENV_DECAY ? 1e-5 : 0.0002;
  const double expected = delta > threshold ? tau * log(delta / threshold) : 0;
  const double tolerance = 2 + 0.001 * expected;
  int n = 0, valid = 1;
  CHECK(env->stage == stage);
  while (env->stage == stage && env->level != target && n < expected + tolerance) {
    float prev = env->level;
    float x = juno_env_tick(env);
    ++n;
    if (!isfinite(x) || (start < target ? (x < prev || x > target) : (x > prev || x < target))) {
      valid = 0;
      break;
    }
    if (n % 1024 == 0 && x != target) {
      double ref = target + (start - target) * exp(-n / tau);
      if (fabs(x - ref) > 2e-5) valid = 0;
    }
  }
  printf("  stage %d -> %d, ticks %d (ref %.1f), level %.9f\n",
         stage, env->stage, n, expected, env->level);
  CHECK(valid && fabs(n - expected) <= tolerance && env->level == target);
  CHECK(env->stage == (stage == JUNO_ENV_RELEASE ? JUNO_ENV_IDLE : JUNO_ENV_DECAY));
}

static void envelopes(Mixer *m) {
  JunoEngine *e = &m->strips[1].engine;
  float p[JUNO_NPARAMS];
  factory_params(1, p);
  for (int i = 0; i < JUNO_NPARAMS; ++i) juno_engine_set_param(e, i, p[i]);
  printf("%s, full voice renderer\n", factory_name(1));
  juno_engine_note_on(e, 60, 1);
  JunoEnv *env = &e->voices[0].env;
  int n = 0;
  while (n < 18 * APP_SR && !(env->stage == JUNO_ENV_DECAY && env->level == p[JUNO_SUSTAIN])) {
    blocks(m, 1);
    n += APP_BLOCK;
  }
  printf("  samples %d, stage %d, level %.9f\n", n, env->stage, env->level);
  CHECK(env->stage == JUNO_ENV_DECAY && env->level == p[JUNO_SUSTAIN]);
  juno_engine_note_off(e, 60);
  CHECK(env->stage == JUNO_ENV_RELEASE);
  juno_engine_note_on(e, 64, 1);
  CHECK(count(e, 60) == 1 && count(e, 64) == 1);
  mixer_panic(m);

  /* Dry factory pad: release in mid-decay, wait 125 ms, then play a
   * different pitch. Check actual bus output, not only the slot count.
   * The new slow attack alone cannot supply the level of the old pad. */
  juno_engine_set_param(e, JUNO_CHORUS, 0);
  juno_engine_set_param(e, JUNO_REVERB, 0);
  juno_engine_set_param(e, JUNO_DELAY, 0);
  juno_engine_note_on(e, 60, 1);
  blocks(m, 1800);
  CHECK(env->stage == JUNO_ENV_DECAY && env->level > env->sustain);
  juno_engine_note_off(e, 60);
  blocks(m, 43);
  float before = env->level;
  juno_engine_note_on(e, 64, 1);
  CHECK(env->stage == JUNO_ENV_RELEASE && env->level == before);
  float left[APP_BLOCK], right[APP_BLOCK], peak = 0;
  CHECK(mixer_render(m, left, right, APP_BLOCK) == JUNO_OK);
  for (int i = 0; i < APP_BLOCK; ++i) {
    CHECK(isfinite(left[i]) && left[i] == right[i]);
    if (fabsf(left[i]) > peak) peak = fabsf(left[i]);
  }
  printf("  dry transition first block peak %.6f\n", peak);
  CHECK(peak > 0.01f && env->level < before && env->level > 0.99f * before);
  mixer_panic(m);

  JunoEnv a;
  const float attack[] = {0.68f, 0.69f, p[JUNO_ATTACK], 1.0f};
  const float sustain[] = {0, p[JUNO_SUSTAIN], 0.99f, 1};
  for (int i = 0; i < 4; i++) {
    float t = juno_expmap(attack[i], 0.001f, 6.0f);
    printf("attack %.2f\n", attack[i]);
    juno_env_init(&a, APP_SR);
    juno_env_set(&a, t, 12, sustain[i], 12);
    juno_env_gate_on(&a);
    segment(&a, JUNO_ENV_ATTACK, t, 1);
    printf("decay 1.00 to %.2f\n", sustain[i]);
    juno_env_init(&a, APP_SR);
    juno_env_set(&a, t, 12, sustain[i], 12);
    a.level = 1;
    a.stage = JUNO_ENV_DECAY;
    segment(&a, JUNO_ENV_DECAY, 12, sustain[i]);
    CHECK(juno_env_tick(&a) == sustain[i]);
  }
  for (int i = 0; i < 2; i++) {
    float r = juno_expmap(i ? 1 : p[JUNO_RELEASE], 0.004f, 12);
    juno_env_set(&a, 1, 1, 1, r);
    a.level = 1;
    a.stage = JUNO_ENV_DECAY;
    juno_env_gate_off(&a);
    segment(&a, JUNO_ENV_RELEASE, r, 0);
  }
  juno_env_gate_on(&a);
  for (int i = 0; i < 5000; i++) juno_env_tick(&a);
  CHECK(a.stage == JUNO_ENV_ATTACK && a.level > 0);
  juno_env_gate_off(&a);
  juno_env_set(&a, 1, 1, 0.2f, 0.5f);
  segment(&a, JUNO_ENV_RELEASE, 0.5, 0);
  juno_env_gate_on(&a);
  segment(&a, JUNO_ENV_ATTACK, 1, 1);
  for (int i = 0; i < APP_SR; ++i) juno_env_tick(&a);
  CHECK(a.stage == JUNO_ENV_DECAY && a.level > 0.2f && a.level < 0.9f);
  juno_env_set(&a, 1, 2, 0.9f, 1); /* reverse direction mid-decay */
  segment(&a, JUNO_ENV_DECAY, 2, 0.9f);
  juno_env_set(&a, 1, 1, 0.2f, 1);
  segment(&a, JUNO_ENV_DECAY, 1, 0.2f);
}

/* Host only: same events at full and quarter strip level, measuring both
 * channels. No timing threshold: the host is not a device benchmark. */
static void stress(int unison, float second) {
  Mixer m[2];
  float l[2][APP_BLOCK], r[2][APP_BLOCK];
  double err = 0, energy = 0, peak = 0, total = 0, worst = 0;
  int rails = 0, maxActive = 0;
  const int notes[] = {36, 40, 43, 48, 38, 42, 45, 50};
  const int steps = 2000;
  for (int j = 0; j < 2; ++j) {
    init(&m[j]);
    mix_master_set(&m[j].master, JUNO_MASTER_REV_DECAY, 1, APP_SR);
    mix_master_set(&m[j].master, JUNO_MASTER_REV_RETURN, 1, APP_SR);
    for (int s = 0; s < 2; ++s) {
      JunoEngine *e = &m[j].strips[s].engine;
      m[j].strips[s].level = (s ? second : 1) * (j ? 0.25f : 1);
      juno_engine_set_param(e, JUNO_UNISON, unison ? 5 : 0);
      juno_engine_set_param(e, JUNO_VOLUME, 1);
      juno_engine_set_param(e, JUNO_SUB, 0.6f);
      juno_engine_set_param(e, JUNO_PULSE, 0.5f);
      juno_engine_set_param(e, JUNO_SUSTAIN, 1);
      juno_engine_set_param(e, JUNO_RELEASE, 0.76f);
      juno_engine_set_param(e, JUNO_CHORUS, 3);
      juno_engine_set_param(e, JUNO_DELAY, 0.5f);
      juno_engine_set_param(e, JUNO_REVERB, 1);
    }
  }
  for (int b = 0; b < steps; ++b) {
    for (int j = 0; j < 2; ++j) {
      for (int ch = 1; ch <= 2; ++ch) {
        int note = notes[(b / 24) % 8] + (ch - 1) * 7;
        if (b % 24 == 0) mixer_note_on(&m[j], ch, note, 1);
        if (b % 24 == 12) mixer_note_off(&m[j], ch, note);
      }
      struct timespec start, end;
      clock_gettime(CLOCK_MONOTONIC, &start);
      CHECK(mixer_render(&m[j], l[j], r[j], APP_BLOCK) == JUNO_OK);
      clock_gettime(CLOCK_MONOTONIC, &end);
      double us = 1e6 * (double)(end.tv_sec - start.tv_sec) + 1e-3 * (double)(end.tv_nsec - start.tv_nsec);
      total += us;
      if (us > worst) worst = us;
    }
    int active = count(&m[0].strips[0].engine, -1) + count(&m[0].strips[1].engine, -1);
    if (active > maxActive) maxActive = active;
    if (b < 18) continue; /* skip first 52 ms */
    for (int i = 0; i < APP_BLOCK; ++i) {
      for (int c = 0; c < 2; ++c) {
        double x = c ? r[0][i] : l[0][i];
        double d = x - 4.0 * (c ? r[1][i] : l[1][i]);
        energy += x*x;
        err += d*d;
        if (fabs(x) > peak) peak = fabs(x);
        if (fabs(x) >= 0.98) ++rails;
      }
    }
  }
  CHECK(energy > 0 && isfinite(energy) && isfinite(err));
  printf("%s levels 1/%.2f, max slots %d, peak %.4f rails %d residual %.3f%%, mean/max %.2f/%.2f us\n",
         unison ? "unison" : "poly", second, maxActive, peak, rails,
         100 * sqrt(err / energy), total / (2 * steps), worst);
  for (int j = 0; j < 2; ++j) mixer_free(&m[j]);
}

int main(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "--stress")) {
    stress(0, 0.5f);
    stress(0, 1);
    stress(1, 1);
  } else {
    Mixer m;
    init(&m);
    printf("host mixer heap %zu bytes, envelope %zu bytes\n", mixer_heap_bytes(&m), sizeof(JunoEnv));
    tails(&m, 1);
    tails(&m, 2);
    allocation(&m);
    envelopes(&m);
    mixer_free(&m);
  }
  printf("P0 failures: %d\n", failures);
  return failures != 0;
}
