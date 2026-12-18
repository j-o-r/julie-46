/* Device-sized, mono delay before chorus. Use the mixer to program the
 * line, then inject a single impulse into the settled delay itself. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "synth/engine.h"
#include "mixer.h"
#include "edit.h"
#include "instrument.h"
#include "juno_abi.h"
#include "midi_router.h"

static int failures;
#define CHECK(x) do { if (!(x)) { if (failures < 10) printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static void render(Mixer *m) {
  float l[APP_BLOCK], r[APP_BLOCK];
  if (mixer_render(m, l, r, APP_BLOCK) != JUNO_OK) exit(2);
}

static int echo(JunoDelay *d) {
  float x[APP_BLOCK] = {0}, peak = 0;
  int at = -1;
  x[0] = 1;
  for (int b = 0; b * APP_BLOCK < APP_SR / 2 + APP_BLOCK; ++b) {
    juno_delay_process(d, x, x, APP_BLOCK);
    if (!b) CHECK(x[0] == 1); /* additive dry */
    for (int i = 0; i < APP_BLOCK; ++i) {
      if ((b || i) && x[i] > peak) { peak = x[i]; at = b * APP_BLOCK + i; }
    }
    memset(x, 0, sizeof x);
  }
  CHECK(peak > 0.25f);
  return at;
}

static void sweep(void) {
  static const float positions[] = {0, 0.1f, 0.3f, 0.35f, 0.42f, 0.5f, 0.75f, 1};
  Mixer m;
  if (mixer_init_budget(&m, APP_SR, APP_SYNTH_TRACKS, APP_BLOCK, APP_DELAY_MAX_S, 0, 1)) exit(2);
  CHECK(m.nstrips == 2 && APP_DELAY_MAX_S == 0.50f);
  CHECK(m.strips[0].delay.buf != m.strips[1].delay.buf);
  for (int s = 0; s < m.nstrips; ++s) {
    CHECK(m.strips[s].chorus.size == 512);
    CHECK(m.strips[s].delay.size == APP_SR / 2 + 8);
    mixer_set_strip_param(&m, s, JUNO_DELAY, 1);
    mixer_set_strip_param(&m, s, JUNO_DELAY_FB, 0);
    mixer_set_strip_param(&m, s, JUNO_DELAY_TONE, 1);
  }
  mixer_set_strip_param(&m, 1, JUNO_DELAY_TIME, 0.5f);
  JunoDelay *d = &m.strips[0].delay;
  puts("raw   target ms   echo frame   echo ms");
  for (size_t k = 0; k < sizeof positions / sizeof positions[0]; ++k) {
    float raw = positions[k];
    mixer_set_strip_param(&m, 0, JUNO_DELAY_TIME, raw);
    for (int b = 0; b < 240; ++b) render(&m);
    int at = echo(d);
    double expected = 0.030 * pow(500.0/30.0, raw);
    printf("%.2f  %9.4f   %10d   %7.3f\n", raw, 1000 * d->targetTime, at, at * 1000.0 / APP_SR);
    CHECK(fabs(d->targetTime - expected) < 1e-6);
    /* The damped, interpolated peak can land one sample either side. */
    CHECK(fabs(at - APP_SR * expected) <= 1.1);
    CHECK(fabs(m.strips[1].delay.targetTime - sqrt(0.03*0.50)) < 1e-6);
  }
  CHECK(d->fb == 0);
  /* Both lines must reach half a second, including after a shorter time.
   * Trigger a second impulse to exercise the wrap across the ring end. */
  mixer_set_strip_param(&m, 1, JUNO_DELAY_TIME, 1);
  for (int b = 0; b < 240; ++b) render(&m);
  for (int s = 0; s < m.nstrips; ++s) {
    JunoDelay *line = &m.strips[s].delay;
    int at = echo(line);
    printf("track %d: target %.6f s, settled %.9f s, peak frame %d\n",
           s+1, line->targetTime, line->targetTime + line->timeOffset, at);
    CHECK(line->targetTime == 0.50f && line->timeOffset == 0 && at == APP_SR / 2);
    CHECK(echo(line) == APP_SR / 2);
  }
  float previous = 0;
  for (int n = 0; n <= 127; ++n) {
    float x = (float)n / 127.0f;
    mixer_set_strip_param(&m, 0, JUNO_DELAY_TIME, x);
    render(&m);
    CHECK(d->targetTime > previous && fabs(d->targetTime - 0.03 * pow(500.0/30.0, x)) < 1e-6);
    previous = d->targetTime;
  }
  mixer_set_strip_param(&m, 0, JUNO_DELAY_FB, 1);
  render(&m);
  CHECK(d->fb == 0.95f);
  mixer_free(&m);

  /* A generic long line still uses the original 30..1600 ms range. */
  if (mixer_init(&m, APP_SR, 1, APP_BLOCK)) exit(2);
  mixer_set_strip_param(&m, 0, JUNO_DELAY, 1);
  mixer_set_strip_param(&m, 0, JUNO_DELAY_TIME, 1);
  render(&m);
  CHECK(fabsf(m.strips[0].delay.targetTime - 1.6f) < 1e-5f);
  mixer_free(&m);
}

/* Moving the tap must give the same output on the 16-frame control grid
 * and in whole FM-1 blocks, including repeated writes of the target. */
static void glide(void) {
  JunoDelay a, b;
  float x[APP_BLOCK], whole[APP_BLOCK], parts[APP_BLOCK];
  if (juno_delay_init_max(&a, APP_SR, APP_DELAY_MAX_S) ||
      juno_delay_init_max(&b, APP_SR, APP_DELAY_MAX_S)) exit(2);
  juno_delay_set_mix(&a, 1);
  juno_delay_set_mix(&b, 1);
  for (int k = 0; k < 1200; ++k) {
    float time = (k >= 400 && k < 800) ? 0.03f : 0.50f;
    for (int i = 0; i < APP_BLOCK; ++i) x[i] = (float)sin(0.01 * (k * APP_BLOCK + i));
    juno_delay_set_time(&a, time);
    juno_delay_process(&a, x, whole, APP_BLOCK);
    for (int i = 0; i < APP_BLOCK; i += JUNO_CTRL) {
      juno_delay_set_time(&b, time);
      juno_delay_process(&b, x+i, parts+i, JUNO_CTRL);
    }
    CHECK(!memcmp(whole, parts, sizeof whole));
    if (k == 0) {
      double expected = -0.20 * exp(-APP_BLOCK / (0.040 * APP_SR));
      CHECK(fabs(a.timeOffset - expected) < 1e-5);
    }
  }
  juno_delay_set_time(&a, 0.03f);
  juno_delay_reset(&a);
  CHECK(a.timeOffset == 0 && a.targetTime == 0.03f);
  juno_delay_free(&a);
  juno_delay_free(&b);
}

/* Compare the short chorus rings with the old 80 ms history. Changing
 * the write index changes float interpolation rounding, not the taps.
 * Drive each mode for a full slow sweep, with many ring wraps. */
static void chorus_history(void) {
  JunoChorus small, large;
  if (juno_chorus_init(&small, APP_SR) || juno_chorus_init(&large, APP_SR)) exit(2);
  juno_chorus_free(&large);
  large.size = (int)juno_ceilf(APP_SR * 0.08f);
  large.bufA = calloc((size_t)large.size, sizeof(float));
  large.bufB = calloc((size_t)large.size, sizeof(float));
  if (!large.bufA || !large.bufB) exit(2);
  large.primed = 1;
  unsigned seed = 12345;
  double peak = 0;
  for (int mode = 0; mode <= 3; ++mode) {
    juno_chorus_set_mode(&small, mode);
    juno_chorus_set_mode(&large, mode);
    for (int b = 0; b * APP_BLOCK < 2 * APP_SR; ++b) {
      float x[APP_BLOCK], l[APP_BLOCK], r[APP_BLOCK], refL[APP_BLOCK], refR[APP_BLOCK];
      for (int i = 0; i < APP_BLOCK; ++i) {
        seed = seed * 1664525u + 1013904223u;
        x[i] = (float)(seed >> 8) / 8388608.0f - 1.0f;
      }
      juno_chorus_process(&small, x, APP_BLOCK, l, r);
      juno_chorus_process(&large, x, APP_BLOCK, refL, refR);
      for (int i = 0; i < APP_BLOCK; ++i) {
        CHECK(isfinite(l[i]) && isfinite(r[i]) && isfinite(refL[i]) && isfinite(refR[i]));
        peak = fmax(peak, fmax(fabs(l[i]-refL[i]), fabs(r[i]-refR[i])));
      }
    }
    if (!mode) CHECK(peak == 0);
  }
  printf("chorus %d vs %d samples: maximum difference %.8g\n", small.size, large.size, peak);
  CHECK(peak < 0.00005);
  juno_chorus_free(&small);
  juno_chorus_free(&large);
}

static void controls(void) {
  if (instrument_init()) exit(2);
  int page = -1, pages = 0;
  for (int p = 0; p < edit_pages(); ++p) {
    if (!strcmp(edit_group_name(p), "DELAY")) {
      if (!pages) page = p;
      ++pages;
    }
  }
  CHECK(pages == 1 && page == 10 && edit_pages() == 13);
  for (int i = 0; i < juno_abi_param_count(); ++i) {
    const char *name = juno_abi_param_name(i);
    CHECK(name && strcmp(name, "delaySync") && strcmp(name, "bpm"));
  }
  const int ids[] = {JUNO_DELAY, JUNO_DELAY_TIME, JUNO_DELAY_FB, JUNO_DELAY_TONE};
  for (int k = 0; k < EDIT_SLOTS; ++k) {
    int src, id;
    CHECK(edit_slot(page, k, &src, &id, NULL) && src == EDIT_PARAM && id == ids[k]
          && edit_cc(src, id) == 94+k);
  }
  float other = edit_value(1, page, 1);
  int last = -1;
  for (int n = 0; n <= 127; ++n) {
    unsigned char msg[3] = {0xb0, 95, (unsigned char)n};
    char label[12], expected[32];
    midi_router_message(msg);
    float x = edit_value(0, page, 1);
    CHECK(x == (float)n / 127.0f && edit_value(1, page, 1) == other);
    edit_format(EDIT_PARAM, JUNO_DELAY_TIME, x, label, (int)sizeof label);
    int tenths = (int)lround(300.0 * pow(500.0/30.0, x));
    snprintf(expected, sizeof expected, "%d.%d ms", tenths/10, tenths%10);
    CHECK(!strcmp(label, expected) && tenths > last);
    last = tenths;
  }
  edit_nudge(0, page, 1, -64);
  CHECK(edit_value(0, page, 1) == 0);
  edit_nudge(0, page, 1, 64);
  CHECK(edit_value(0, page, 1) == 1);
  instrument_shutdown();
}

int main(void) {
  sweep();
  glide();
  chorus_history();
  controls();
  printf("Delay failures: %d\n", failures);
  return failures != 0;
}
