/* Drive the actual shared-room output curve without exciting the tank.
 * The mixer supplies the weighted direct term. Opposite polarities exercise
 * both channels in place, just as mixer_render calls the room. */
#include <math.h>
#include <stdio.h>
#include "synth/engine.h"
#include "juno_fx.h"

int main(void) {
  JunoReverb room;
  float l[APP_BLOCK], r[APP_BLOCK], silence[APP_BLOCK] = {0};
  float prev = 0.0f;
  if (juno_reverb_init(&room, APP_SR) != JUNO_OK) return 2;
  juno_reverb_set_return(&room, 1.0f);
  /* Measure the settled curve, not the bypass-to-room transition. */
  for (int i = 0; i < 120; ++i)
    juno_reverb_process(&room, silence, silence, l, r, APP_BLOCK, silence, silence);
  for (int base = 0; base <= 80000; base += APP_BLOCK) {
    for (int i = 0; i < APP_BLOCK; ++i) {
      l[i] = (float)(base + i) / 10000.0f;
      r[i] = -l[i];
    }
    juno_reverb_process(&room, l, r, l, r, APP_BLOCK, silence, silence);
    for (int i = 0; i < APP_BLOCK; ++i) {
      float x = (float)(base + i) / 10000.0f;
      float y = l[i];
      /* At one knee width above onset, the output must be 0.74.
       * This distinguishes the intended bend from a hard clamp. */
      if (!isfinite(y) || r[i] != -y || y < prev || y > x || y > 0.76f ||
          (x <= 0.70f && y != x) ||
          (base + i == 7600 && fabsf(y - 0.74f) > 1e-6f)) {
        fprintf(stderr, "room curve failed: x=%.9g L=%.9g R=%.9g previous=%.9g\n",
                x, y, r[i], prev);
        juno_reverb_free(&room);
        return 1;
      }
      prev = y;
    }
  }
  juno_reverb_free(&room);
  puts("PASS  room curve: linear through 0.70, symmetric, monotonic, bounded at 0.76");
  return 0;
}
