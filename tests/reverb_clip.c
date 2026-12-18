/*  Host measurement of the reverb clipping.
 *
 *  The engine is float and uses the board fastmath, the same on the host
 *  and the device. The accumulators below are long double so the
 *  measurement itself is not rounded to the width it is measuring.
 *
 *  Clipping here is not only a sample stuck at ±1. The bus rounds the sum
 *  before the master, so a chord can be bent without ever reaching the rail.
 *  The same notes are rendered twice, at strip level 1 and at 1/4. The strip
 *  level sits after the voice and before the reverb, so a linear tank comes
 *  back four times larger and the two renders cancel. Whatever is left is
 *  distortion added by the reverb and the master.
 *
 *  Exit 1: an overlapping gesture distorts and the spaced pairs do not.
 *  That is the problem as played. Exit 0: those gestures are as clean as
 *  the pairs. Exit 2: the harness was not built in single precision.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "juno_abi.h"
#include "juno_state.h"
#include "synth/engine.h"

/*  juno_s is the engine's only width. An 8 means this file was built
 *  against a double state and is not measuring the device. */
enum { COEF_BYTES = sizeof(juno_s) };

enum { SR = APP_SR, BLOCK = APP_BLOCK, SECONDS = 4, N = SR * SECONDS };

/*  A spaced pair stays under this. Overlapping notes above it are the
 *  bend the playing reports. One percent is enough to hear; the stock
 *  voice measures as zero. */
static const double DISTORT = 0.01;

typedef struct {
  float vol, sub, pulse;
} Voice;

/*  notes[0 .. nnotes) is a chord, struck together on every attack.
 *  When walk is set, attack k plays notes[k % nnotes] alone. gap 0 holds
 *  the chord for the whole render. gate 0 leaves the notes down.
 *  Left and right are both kept: the tank is stereo, and one side can
 *  bend while the other stays under the knee. */
static int render(float *left, float *right, float level, float rev,
                  const Voice *voice, const int *notes, int nnotes, int walk,
                  int gap, int gate, int attacks) {
  int frame = 0;
  int k;

  if (juno_abi_init_budget(SR, APP_SYNTH_TRACKS, BLOCK, APP_DELAY_MAX_S, 0, 1) != 0) return -1;
  juno_abi_set_strip_level(0, level);
  juno_abi_set_param(0, JUNO_VOLUME, voice->vol);
  juno_abi_set_param(0, JUNO_SUB, voice->sub);
  juno_abi_set_param(0, JUNO_PULSE, voice->pulse);
  juno_abi_set_param(0, JUNO_SAW, 1.0f);
  juno_abi_set_param(0, JUNO_REVERB, rev);
  juno_abi_set_master_field(JUNO_MASTER_REV_DECAY, 1.0f);
  juno_abi_set_master_field(JUNO_MASTER_REV_RETURN, 1.0f);

  for (k = 0; k < attacks; k++) {
    int on = gap > 0 ? k * gap : 0;
    int off = on + gate;
    int n, count;
    if (on >= N) break;
    while (frame + BLOCK <= on && frame + BLOCK <= N) {
      juno_abi_render(BLOCK);
      memcpy(left + frame, juno_abi_out_l(), sizeof(float) * (size_t)BLOCK);
      memcpy(right + frame, juno_abi_out_r(), sizeof(float) * (size_t)BLOCK);
      frame += BLOCK;
    }
    count = walk ? 1 : nnotes;
    for (n = 0; n < count; n++) {
      int pitch = walk ? notes[k % nnotes] : notes[n];
      juno_abi_note_on(1, pitch, 1.0f);
    }
    if (gate <= 0) continue;
    while (frame + BLOCK <= off && frame + BLOCK <= N) {
      juno_abi_render(BLOCK);
      memcpy(left + frame, juno_abi_out_l(), sizeof(float) * (size_t)BLOCK);
      memcpy(right + frame, juno_abi_out_r(), sizeof(float) * (size_t)BLOCK);
      frame += BLOCK;
    }
    for (n = 0; n < count; n++) {
      int pitch = walk ? notes[k % nnotes] : notes[n];
      juno_abi_note_off(1, pitch);
    }
  }
  while (frame + BLOCK <= N) {
    juno_abi_render(BLOCK);
    memcpy(left + frame, juno_abi_out_l(), sizeof(float) * (size_t)BLOCK);
    memcpy(right + frame, juno_abi_out_r(), sizeof(float) * (size_t)BLOCK);
    frame += BLOCK;
  }
  juno_abi_shutdown();
  return frame;
}

/*  rms(full - 4*quiet) / rms(full), the peak, and how many samples sit on
 *  the output rail. The first 50 ms is the mix ramp and is left out. */
static void measure(const float *full, const float *quiet, int n,
                    double *dist, double *peak, double *rails) {
  long double e2 = 0.0L, s2 = 0.0L;
  int i, used = 0, rail = 0;
  double pk = 0.0;
  int skip = SR / 20;

  for (i = skip; i < n; i++) {
    double s = (double)full[i];
    double err = s - 4.0 * (double)quiet[i];
    double a = s < 0.0 ? -s : s;
    e2 += (long double)err * (long double)err;
    s2 += (long double)s * (long double)s;
    if (a > pk) pk = a;
    if (a >= 0.98) rail++;
    used++;
  }
  *dist = s2 > 0.0L ? sqrt((double)(e2 / s2)) : 0.0;
  *peak = pk;
  *rails = used > 0 ? (double)rail / (double)used : 0.0;
}

static const int PAIR[]  = {60, 67};
static const int FOUR[]  = {60, 64, 67, 72};
static const int FIVE[]  = {60, 64, 67, 72, 76};
static const int NOTE[]  = {48};
static const int RUN[]   = {36, 38, 40, 42, 44};
static const int LPAIR[] = {48, 55};
static const int LFOUR[] = {36, 40, 43, 48};
static const int LFIVE[] = {36, 40, 43, 48, 52};
static const int LNOTE[] = {36};

/*  Stock is the voice the box boots with. Loud is volume, sub and pulse
 *  turned up, in the low register, which is where the sum reaches the bus. */
static const Voice STOCK = {0.75f, 0.22f, 0.30f};
static const Voice LOUD  = {1.00f, 0.60f, 0.50f};
static const Voice FAT   = {1.00f, 0.80f, 0.60f};

typedef struct {
  const char *name;
  const Voice *voice;
  const int *notes;
  int nnotes;
  int walk;
  int gap;       /* samples between attacks; 0 = one held chord */
  int gate;      /* samples the notes stay down; 0 = held */
  int attacks;
  float rev;
  int role;      /* 0 spaced pair, 1 overlapping notes, 2 reverb off */
} Gesture;

int main(void) {
  /*  400 ms between attacks. 125 ms is a 16th at 120, 70 ms is the denser
   *  run. All three are multiples of the 128-sample block the device renders. */
  const int pause = 137 * BLOCK;
  const int sixteenth = 43 * BLOCK;
  const int quicker = 24 * BLOCK;
  const Gesture g[] = {
    { "stock 2 notes, pause", &STOCK, PAIR,  2, 0, pause,     pause / 3,      8, 1.0f, 0 },
    { "stock 4 notes",        &STOCK, FOUR,  4, 0, pause,     pause / 3,      8, 1.0f, 1 },
    { "stock 5 notes",        &STOCK, FIVE,  5, 0, pause,     pause / 3,      8, 1.0f, 1 },
    { "stock 5 held",         &STOCK, FIVE,  5, 0, 0,         0,              1, 1.0f, 1 },
    { "stock fast 1/16",      &STOCK, NOTE,  1, 0, sixteenth, sixteenth / 2, 40, 1.0f, 1 },
    { "stock fast run",       &STOCK, RUN,   5, 1, quicker,   quicker / 2,   60, 1.0f, 1 },
    { "stock 5, reverb off",  &STOCK, FIVE,  5, 0, pause,     pause / 3,      8, 0.0f, 2 },
    { "loud 2 notes, pause",  &LOUD,  LPAIR, 2, 0, pause,     pause / 3,      8, 1.0f, 0 },
    { "loud 4 notes",         &LOUD,  LFOUR, 4, 0, pause,     pause / 3,      8, 1.0f, 1 },
    { "loud 5 notes",         &LOUD,  LFIVE, 5, 0, pause,     pause / 3,      8, 1.0f, 1 },
    { "loud 5 held",          &LOUD,  LFIVE, 5, 0, 0,         0,              1, 1.0f, 1 },
    { "loud fast 1/16",       &LOUD,  LNOTE, 1, 0, sixteenth, sixteenth / 2, 40, 1.0f, 1 },
    { "loud fast run",        &LOUD,  RUN,   5, 1, quicker,   quicker / 2,   60, 1.0f, 1 },
    { "fat fast run",         &FAT,   RUN,   5, 1, quicker,   quicker / 2,   60, 1.0f, 1 },
    { "loud 5, reverb off",   &LOUD,  LFIVE, 5, 0, pause,     pause / 3,      8, 0.0f, 2 },
  };
  float *fullL = (float *)malloc(sizeof(float) * (size_t)N);
  float *fullR = (float *)malloc(sizeof(float) * (size_t)N);
  float *quietL = (float *)malloc(sizeof(float) * (size_t)N);
  float *quietR = (float *)malloc(sizeof(float) * (size_t)N);
  int i, overlap_bad = 0, pair_bad = 0, dry_bad = 0;
  int rc = 0;
  char overlap_names[512];
  char dry_names[256];
  overlap_names[0] = 0;
  dry_names[0] = 0;

  printf("precision: %s (coefficient width %d bytes, sr %d, block %d)\n",
         COEF_BYTES == 4 ? "single, device math" : "HOST DOUBLE — not the device",
         COEF_BYTES, SR, BLOCK);
  printf("send 100 (except dry), return 100, decay 100, strip level 1 against 1/4\n");
  printf("stock: volume 75, sub 22, pulse 30\n");
  printf("loud:  volume 100, sub 60, pulse 50, low notes\n");
  printf("fat:   volume 100, sub 80, pulse 60, the fast run\n");
  printf("distort compares the full render with four times a quarter-level render. 0%% is linear.\n");
  printf("rail is samples stuck at ±1. The bus bends earlier, so a row can distort with no rail.\n");
  printf("%-22s %8s %8s %10s\n", "gesture", "peak", "rail", "distort");

  if (COEF_BYTES != 4 || !fullL || !fullR || !quietL || !quietR) {
    free(fullL); free(fullR); free(quietL); free(quietR);
    return 2;
  }

  for (i = 0; i < (int)(sizeof g / sizeof g[0]); i++) {
    double distL, peakL, railsL, distR, peakR, railsR;
    double dist, peak, rails;
    int gap = g[i].gap > 0 ? g[i].gap : N;
    int nfull = render(fullL, fullR, 1.0f, g[i].rev, g[i].voice,
                       g[i].notes, g[i].nnotes, g[i].walk,
                       gap, g[i].gate, g[i].attacks);
    int nquiet = render(quietL, quietR, 0.25f, g[i].rev, g[i].voice,
                        g[i].notes, g[i].nnotes, g[i].walk,
                        gap, g[i].gate, g[i].attacks);
    if (nfull < N - BLOCK || nquiet != nfull) {
      printf("%-22s  render failed\n", g[i].name);
      rc = 2;
      break;
    }
    measure(fullL, quietL, nfull, &distL, &peakL, &railsL);
    measure(fullR, quietR, nfull, &distR, &peakR, &railsR);
    dist = distL > distR ? distL : distR;
    peak = peakL > peakR ? peakL : peakR;
    rails = railsL > railsR ? railsL : railsR;
    printf("%-22s %8.3f %7.2f%% %9.2f%%\n",
           g[i].name, peak, rails * 100.0, dist * 100.0);
    if (dist >= DISTORT || rails > 0.0) {
      if (g[i].role == 1) {
        overlap_bad++;
        snprintf(overlap_names + strlen(overlap_names),
                 sizeof overlap_names - strlen(overlap_names),
                 "%s%s", overlap_names[0] ? ", " : "", g[i].name);
      }
      if (g[i].role == 0) pair_bad++;
      if (g[i].role == 2) {
        dry_bad++;
        snprintf(dry_names + strlen(dry_names),
                 sizeof dry_names - strlen(dry_names),
                 "%s%s", dry_names[0] ? ", " : "", g[i].name);
      }
    }
  }

  free(fullL); free(fullR); free(quietL); free(quietR);
  if (rc != 0) return rc;
  if (overlap_bad > 0 && pair_bad == 0) {
    printf("problem reproduced: %s\n", overlap_names);
    printf("the spaced pairs stay clean\n");
    if (dry_bad > 0)
      printf("also clips with reverb off: %s\n", dry_names);
    return 1;
  }
  if (overlap_bad > 0) {
    printf("problem reproduced, and a spaced pair distorts too: %s\n", overlap_names);
    return 1;
  }
  printf("not reproduced: overlapping notes stay as clean as the spaced pair\n");
  return 0;
}
