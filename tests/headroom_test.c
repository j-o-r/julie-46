/* just headroom: host-only taps from headroom.patch. No change to the DSP
 * used by check, clip or firmware. For each stage, compare a full-level
 * render with 4x a quarter-level render, like reverb_clip.c. Also count
 * hits in the quiet reference: it is not always linear under overload. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "synth/engine.h"
#include "mixer.h"

static const float ROOM_KNEE = 0.70f;  /* reverb_bus(), before master trim */

enum { BUS, DRY, WET, SUM, ROOM, CEILING, TRIM, OUT, STAGES };
typedef struct {
  float x[STAGES];
  int room, master;
} Sample;
typedef struct {
  double energy[STAGES], error[STAGES];
  float peak[STAGES];
  int knee, limited, clamped, rail, quietHits, overLinearLimit;
} Stats;

static Sample block[2][2][APP_BLOCK];
static int pass;

/* Record the room path separately from the part bypassing the limiter. */
void trace_room(int i, int ch, float dry, float wet) {
  Sample *s = &block[pass][ch][i];
  s->room++;
  s->x[DRY] = dry;
  s->x[WET] = wet;
  s->x[SUM] = dry + wet;
}

void trace_master(int i, int ch, float input, float limited, float trimmed) {
  Sample *s = &block[pass][ch][i];
  s->master++;
  s->x[ROOM] = input; /* tape and compressor are off */
  s->x[CEILING] = limited;
  s->x[TRIM] = trimmed;
  if (!s->room) s->x[DRY] = s->x[SUM] = input;
}

static void require(int ok, const char *why) {
  if (!ok) { fprintf(stderr, "headroom: %s\n", why); exit(2); }
}

static void measure(Stats *a, const Sample *full, const Sample *quiet, int scale) {
  const float *x = full->x, *q = quiet->x;
  for (int k = 0; k < STAGES; ++k) {
    double d = x[k] - (double)scale * q[k];
    require(isfinite(d), "non-finite sample");
    a->energy[k] += (double)x[k] * x[k];
    a->error[k] += d * d;
    if (fabsf(x[k]) > a->peak[k]) a->peak[k] = fabsf(x[k]);
  }
  a->knee += full->room && fabsf(x[SUM]) > ROOM_KNEE;
  a->limited += x[ROOM] != x[CEILING];
  a->clamped += x[TRIM] != x[OUT];
  a->rail += fabsf(x[OUT]) >= 0.98f; /* same proxy as just clip */
  a->quietHits += (quiet->room && fabsf(q[SUM]) > ROOM_KNEE) ||
                  q[ROOM] != q[CEILING] || q[TRIM] != q[OUT];
  /* How often would the linear sum exceed full scale at default trim? */
  a->overLinearLimit += fabsf(x[SUM]) * 1.25f > 1.0f;
}

static double residual(const Stats *a, int k) {
  return a->energy[k] ? 100 * sqrt(a->error[k] / a->energy[k]) : 0;
}

typedef struct {
  const char *name;
  int chord;       /* 4/5 note-ons: loud rows from reverb_clip.c; 0: P0 run */
  float second;    /* 0: only track 1 plays */
  int chorus, delay, unison;
} Case;

static void setup(Mixer *m, const Case *p, float level, int room) {
  require(mixer_init_budget(m, APP_SR, APP_SYNTH_TRACKS, APP_BLOCK, APP_DELAY_MAX_S, 0, 1) == JUNO_OK,
          "init failed");
  require(!m->master.compOn && !m->master.tape.amtTarget && m->master.ceiling == 0.95f &&
          m->master.outGain == 1.25f, "master defaults changed; review measurement assumptions");
  mix_master_set(&m->master, JUNO_MASTER_REV_DECAY, 1, APP_SR);
  mix_master_set(&m->master, JUNO_MASTER_REV_RETURN, 1, APP_SR);
  for (int s = 0; s < APP_SYNTH_TRACKS; ++s) {
    JunoEngine *e = &m->strips[s].engine;
    m->strips[s].level = level * (s ? p->second : 1.0f);
    juno_engine_set_param(e, JUNO_VOLUME, 1);
    juno_engine_set_param(e, JUNO_SUB, 0.6f);
    juno_engine_set_param(e, JUNO_PULSE, 0.5f);
    juno_engine_set_param(e, JUNO_REVERB, room ? 1 : 0);
    if (!p->chord) {
      juno_engine_set_param(e, JUNO_SUSTAIN, 1);
      juno_engine_set_param(e, JUNO_RELEASE, 0.76f);
      juno_engine_set_param(e, JUNO_UNISON, p->unison ? 5 : 0);
      juno_engine_set_param(e, JUNO_CHORUS, p->chorus ? 3 : 0);
      juno_engine_set_param(e, JUNO_DELAY, p->delay ? 0.5f : 0);
    }
  }
}

static void play(Mixer *m, const Case *p, int b) {
  static const int chord[] = {36, 40, 43, 48, 52};
  static const int run[] = {36, 40, 43, 48, 38, 42, 45, 50};
  if (p->chord) {
    if (b >= 8 * 137) return;
    for (int k = 0; k < p->chord; ++k) {
      if (b % 137 == 0) mixer_note_on(m, 1, chord[k], 1);
      if (b % 137 == 137 / 3) mixer_note_off(m, 1, chord[k]);
    }
  } else {
    for (int ch = 1; ch <= (p->second ? 2 : 1); ++ch) {
      int note = run[(b / 24) % 8] + (ch - 1) * 7;
      if (b % 24 == 0) mixer_note_on(m, ch, note, 1);
      if (b % 24 == 12) mixer_note_off(m, ch, note);
    }
  }
}

static void run_case(const Case *p, int room, int scale) {
  int steps = p->chord ? 4 * APP_SR / APP_BLOCK : 2000;
  int skip = p->chord ? APP_SR / 20 : 18 * APP_BLOCK;
  Mixer m[2];
  Stats stats[2] = {0};
  setup(&m[0], p, 1, room);
  setup(&m[1], p, 1.0f / (float)scale, room);
  for (int b = 0; b < steps; ++b) {
    memset(block, 0, sizeof block);
    for (pass = 0; pass < 2; ++pass) {
      float out[2][APP_BLOCK];
      play(&m[pass], p, b);
      require(mixer_render(&m[pass], out[0], out[1], APP_BLOCK) == JUNO_OK, "render failed");
      for (int ch = 0; ch < 2; ++ch) {
        const float *bus = ch ? m[pass].busR : m[pass].busL;
        for (int i = 0; i < APP_BLOCK; ++i) {
          Sample *s = &block[pass][ch][i];
          require(s->room == room && s->master == 1 && s->x[ROOM] == bus[i], "unexpected signal path");
          s->x[BUS] = 0;
          for (int t = 0; t < APP_SYNTH_TRACKS; ++t) {
            const MixStrip *strip = &m[pass].strips[t];
            s->x[BUS] += (ch ? strip->stageR[i] : strip->stageL[i]) * strip->level;
          }
          s->x[OUT] = out[ch][i];
          if (pass && b * APP_BLOCK + i >= skip)
            measure(&stats[ch], &block[0][ch][i], s, scale);
        }
      }
    }
  }
  for (int ch = 0; ch < 2; ++ch) {
    const Stats *a = &stats[ch];
    require(a->energy[OUT] > 0, "silent render");
    printf("%-13s %d %c %d %6d", p->name, room, "LR"[ch], scale, steps * APP_BLOCK - skip);
    for (int k = 0; k < STAGES; ++k) printf(" %5.3f", a->peak[k]);
    printf(" %6d %6d %6d %6d %6d %6d", a->knee, a->limited, a->clamped,
           a->rail, a->quietHits, a->overLinearLimit);
    printf(" %7.4f %7.4f %7.4f %7.4f\n", residual(a, SUM), residual(a, ROOM),
           residual(a, CEILING), residual(a, OUT));
  }
  /* Check the reference itself before relying on the residual. Keep the
   * 4x row for comparison with the original tests even when it clips. */
  int retry = stats[0].quietHits || stats[1].quietHits;
  double stereo = 100 * sqrt((stats[0].error[OUT] + stats[1].error[OUT]) /
                             (stats[0].energy[OUT] + stats[1].energy[OUT]));
  printf("  stereo %s room=%d Q=%d output %.4f%% %s\n", p->name, room, scale,
         stereo, retry ? "(reference limited; retrying)" : "(reference clear)");
  mixer_free(&m[0]);
  mixer_free(&m[1]);
  if (retry) {
    require(scale < 16, "no linear reference found");
    run_case(p, room, 2 * scale);
  }
}

int main(void) {
  const Case cases[] = {
    {"loud4",       4, 0,    0, 0, 0}, {"loud5",       5, 0, 0, 0, 0},
    {"solo-FX",     0, 0,    1, 1, 0}, {"unequal-FX",  0, 0.5f, 1, 1, 0},
    {"both-plain",  0, 1,    0, 0, 0}, {"both-chorus", 0, 1, 1, 0, 0},
    {"both-delay",  0, 1,    0, 1, 0}, {"both-FX",     0, 1, 1, 1, 0},
    {"unison-FX",   0, 1,    1, 1, 1}
  };
  puts("FX = chorus + delay; room 0/1 = send off/full, return and decay full. Peaks through out, then sample counts and residual %.");
  puts("Q = reference divisor; quiet = affected reference samples; >.8 = pre-knee sum too hot for 1.25x trim without limiting.");
  puts("case          R C Q      N   bus   dry   wet   sum  room  ceil  trim   out   knee  limit  clamp   rail  quiet    >.8    sum%   room%   ceil%    out%");
  for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
    for (int room = 0; room <= 1; ++room) run_case(&cases[i], room, 4);
  return 0;
}
