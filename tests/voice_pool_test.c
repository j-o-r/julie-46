/* Structural changes through the app's two-strip ABI. Inspect all six slots,
 * including those outside the allocator's current search range. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "synth/engine.h"
#include "factory.h"
#include "juno_abi.h"
#include "juno_state.h"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static const JunoEngine *start(void) {
  if (juno_abi_init_budget(APP_SR, APP_SYNTH_TRACKS, APP_BLOCK, APP_DELAY_MAX_S, 0, 1)) exit(2);
  juno_abi_set_param(0, JUNO_ATTACK, 0);
  juno_abi_set_param(0, JUNO_SUSTAIN, 1);
  juno_abi_set_param(0, JUNO_RELEASE, 0.76f);
  return juno_abi_strip_engine(0);
}

static void blocks(int n) {
  while (n-- > 0) if (juno_abi_render(APP_BLOCK)) exit(2);
}

static void on(int key) { juno_abi_note_on(1, key, 1); }
static void off(int key) { juno_abi_note_off(1, key); }
static void chord(void) { on(60); on(64); on(67); on(71); blocks(24); }

static int count(const JunoEngine *e, int key, int heldOnly) {
  int n = 0;
  for (int i = 0; i < JUNO_MAX_VOICES; ++i) {
    const JunoVoice *v = &e->voices[i];
    if (v->active && (key < 0 || v->note == key) &&
        (!heldOnly || v->env.stage != JUNO_ENV_RELEASE)) ++n;
  }
  return n;
}

static void pool(const JunoEngine *e, const char *label, int expected) {
  int held = count(e, -1, 1), outside = 0, fading = 0;
  int limit = e->unison ? e->unison : e->polyphony;
  for (int i = 0; i < JUNO_MAX_VOICES; ++i) {
    const JunoVoice *v = &e->voices[i];
    if (i >= limit && v->active && v->env.stage != JUNO_ENV_RELEASE) ++outside;
    if (!v->active && v->fadeLeft) ++fading;
    CHECK(v->index == i && v->source == &v->dcoSrc && v->dcoSrc.state == &v->dcoSource);
  }
  printf("%-20s held=%d outside=%d release=%d fade-only=%d\n", label, held,
         outside, count(e, -1, 0) - held, fading);
  CHECK(held == expected && !outside);
  CHECK(e->polyphonyWanted == -1 && e->unisonWanted == -1);
}

static void shrink(void) {
  const JunoEngine *e = start();
  chord();
  juno_abi_set_param(0, JUNO_POLYPHONY, 0);
  juno_abi_set_param(0, JUNO_GLIDE, 0.5f);
  blocks(2);
  CHECK(e->polyphony == 4 && e->polyphonyWanted == 1 && count(e, -1, 1) == 4);
  float from = e->voices[3].pitch;
  float prev = juno_abi_out_l()[APP_BLOCK-1];
  on(74);
  pool(e, "poly 4 -> 1", 1);
  CHECK(e->polyphony == 1 && e->voices[0].note == 74 && e->voices[0].pitch == from);
  for (int i = 1; i < 4; ++i) CHECK(!e->voices[i].active && e->voices[i].fadeLeft == 128);
  blocks(1);
  float step = fabsf(juno_abi_out_l()[0] - prev);
  printf("poly 4 -> 1: last %.7f, first %.7f, jump %.7f\n", prev, juno_abi_out_l()[0], step);
  CHECK(fabsf(prev) > 0.001f && step < 1e-5f);
  for (int i = 1; i < JUNO_MAX_VOICES; ++i) CHECK(!e->voices[i].active && !e->voices[i].fadeLeft);
  off(71); off(64); off(60); off(67);
  CHECK(count(e, 74, 1) == 1);
  off(74);
  CHECK(!juno_engine_pool_is_busy(e));
  juno_abi_shutdown();
}

static void survivors(void) {
  const JunoEngine *e = start();
  chord();
  JunoVoice last = e->voices[3];
  juno_abi_set_param(0, JUNO_POLYPHONY, 0.2f);
  on(74);
  pool(e, "poly 4 -> 2", 2);
  CHECK(count(e, 71, 1) == 1 && count(e, 74, 1) == 1);
  /* The newest old key fits. Keep its oscillator, filter and envelope. */
  const JunoVoice *v = &e->voices[e->voices[0].note == 71 ? 0 : 1];
  CHECK(v->note == 71 && v->serial == last.serial && v->env.level == last.env.level);
  CHECK(v->dcoSource.dco.phase == last.dcoSource.dco.phase && !memcmp(v->y, last.y, sizeof v->y));
  blocks(1);
  CHECK(v->dcoSource.dco.phase != last.dcoSource.dco.phase);
  juno_abi_set_param(0, JUNO_POLYPHONY, 1);
  CHECK(e->polyphony == 2 && e->polyphonyWanted == 4);
  on(76); on(79);
  pool(e, "widen -> 4", 4);
  on(81);
  CHECK(!count(e, 71, 1) && count(e, 74, 1) && count(e, 81, 1));
  off(71); off(74); off(76); off(79); off(81);
  CHECK(!juno_engine_pool_is_busy(e));
  juno_abi_shutdown();
}

/* If the pool shrinks around a release, preserve it in the vacated slot.
 * Check a retrigger of a high-index survivor, not only a new pitch. */
static void mixed(void) {
  const JunoEngine *e = start();
  chord();
  juno_abi_set_param(0, JUNO_POLYPHONY, 0);
  juno_abi_set_param(0, JUNO_POLYPHONY, 1);
  juno_abi_set_param(0, JUNO_UNISON, 5);
  juno_abi_set_param(0, JUNO_UNISON, 0);
  pool(e, "cancel requests", 4);
  off(60); blocks(1);
  JunoVoice tail = e->voices[0];
  juno_abi_set_param(0, JUNO_POLYPHONY, 0.4f);
  on(71);
  pool(e, "4 -> 3, retrigger", 3);
  CHECK(count(e, 71, 0) == 1 && count(e, 64, 1) && count(e, 67, 1));
  const JunoVoice *moved = &e->voices[3];
  CHECK(moved->note == 60 && moved->env.stage == JUNO_ENV_RELEASE);
  CHECK(moved->env.level == tail.env.level && moved->dcoSource.dco.phase == tail.dcoSource.dco.phase);
  blocks(1);
  CHECK(moved->env.level < tail.env.level && moved->dcoSource.dco.phase != tail.dcoSource.dco.phase);
  juno_abi_shutdown();
}

static void stacks(void) {
  const JunoEngine *e = start();
  juno_abi_set_param(0, JUNO_UNISON, 5);
  on(48); blocks(20);
  juno_abi_set_param(0, JUNO_UNISON, 1);
  blocks(1);
  CHECK(e->unison == 6 && count(e, 48, 1) == 6);
  on(52);
  pool(e, "unison 6 -> 2", 2);
  CHECK(count(e, 52, 1) == 2);
  blocks(1);
  CHECK(count(e, -1, 0) == 2);
  float glide = e->voices[1].pitch;
  juno_abi_set_param(0, JUNO_GLIDE, 0.5f);
  juno_abi_set_param(0, JUNO_UNISON, 0);
  CHECK(e->unison == 2 && count(e, 52, 1) == 2);
  on(55);
  pool(e, "unison 2 -> off", 1);
  CHECK(e->voices[0].pitch == glide && e->voices[0].gainTrim == 1 && e->voices[0].unisonDetune == 0);
  CHECK(count(e, 55, 1) == 1 && !count(e, 52, 1));
  off(48); off(52);
  CHECK(count(e, 55, 1) == 1);
  on(59); on(62); on(65); blocks(1);
  juno_abi_set_param(0, JUNO_UNISON, 1);
  CHECK(count(e, -1, 1) == 4 && !e->unison);
  on(65); /* retrigger also promotes */
  pool(e, "off -> unison 2", 2);
  CHECK(count(e, 65, 1) == 2);
  juno_abi_set_param(0, JUNO_UNISON, 5);
  on(67); /* widen again before rendering the fades */
  pool(e, "unison 2 -> 6", 6);
  CHECK(count(e, 67, 1) == 6);
  off(67);
  CHECK(!juno_engine_pool_is_busy(e));
  juno_abi_panic();
  CHECK(!juno_abi_any_active());
  juno_abi_shutdown();
}

static void releases(void) {
  const JunoEngine *e = start();
  chord();
  off(67); off(71); blocks(1);
  float tail = e->voices[3].env.level;
  juno_abi_set_param(0, JUNO_POLYPHONY, 0.2f);
  on(74);
  pool(e, "shrink with tails", 2);
  CHECK(e->voices[3].env.stage == JUNO_ENV_RELEASE && e->voices[3].env.level == tail);
  blocks(1);
  CHECK(count(e, 67, 0) && count(e, 71, 0));
  on(71); /* matching release above the new bound must not double */
  CHECK(count(e, 71, 0) == 1 && count(e, 71, 1) == 1 && count(e, 67, 0) == 1);
  juno_abi_all_notes_off();
  juno_abi_set_param(0, JUNO_RELEASE, 0);
  blocks(24);
  CHECK(!juno_engine_any_active(e));
  juno_abi_set_param(0, JUNO_UNISON, 5);
  on(36); blocks(10); off(36);
  juno_abi_set_param(0, JUNO_UNISON, 0);
  CHECK(!e->unison && count(e, 36, 0) == 6);
  on(36);
  pool(e, "released stack off", 1);
  CHECK(count(e, 36, 0) == 1);
  juno_abi_shutdown();
}

static void program(void) {
  const JunoEngine *e = start();
  const JunoEngine *other = juno_abi_strip_engine(1);
  float p[JUNO_NPARAMS], fields[JUNO_PATCH_NFIELDS];
  chord(); juno_abi_note_on(2, 41, 1); blocks(1);
  factory_params(0, p);
  for (int i = 0; i < JUNO_PATCH_NFIELDS; ++i) fields[i] = juno_abi_patch_field_default(0, i);
  CHECK(juno_abi_program_change(0, p, fields) == 0);
  CHECK(e->polyphony == 4 && !e->unison && e->polyphonyWanted == 1 && e->unisonWanted == 2);
  blocks(2);
  CHECK(count(e, -1, 1) == 4);
  on(43);
  pool(e, factory_name(0), 2);
  CHECK(e->polyphony == 1 && e->unison == 2 && count(e, 43, 1) == 2);
  off(43); blocks(1);
  CHECK(!juno_engine_pool_is_busy(e) && count(other, 41, 1) == 1);
  juno_abi_shutdown();
}

int main(void) {
  shrink(); survivors(); mixed(); stacks(); releases(); program();
  printf("Voice pool failures: %d\n", failures);
  return failures != 0;
}
