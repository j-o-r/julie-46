#include "screen.h"
#include "engine.h"
#include "juno_abi.h"
#include "patch.h"
#include "strip.h"

#include <stddef.h>
#include <stdio.h>

static int g_focus;

int screen_focus(void) { return g_focus; }

void screen_move(int delta) {
  int row = g_focus + delta;
  int last = APP_SYNTH_TRACKS - 1;
  if (row < 0) row = 0;
  if (row > last) row = last;
  g_focus = row;
}

int screen_select(int track) {
  if (track < 0 || track >= APP_SYNTH_TRACKS) return -1;
  g_focus = track;
  return 0;
}

static const char *shown_name(int track) {
  const char *name = patch_name(track);
  if (!name || !name[0]) return "-";
  return name;
}

int screen_draw(char *dst, int cap, int heap_bytes) {
  int n;
  int t;
  if (!dst || cap < 1) return -1;
  n = snprintf(dst, (size_t)cap, "julie-46\n");
  if (n < 0 || n >= cap) return -1;
  for (t = 0; t < APP_SYNTH_TRACKS; t++) {
    int wrote = snprintf(dst + n, (size_t)(cap - n),
                         "%c%d  %s  ch %d  dco  %s\n",
                         t == g_focus ? '>' : ' ',
                         t + 1,
                         strip_enabled(t) ? "on " : "off",
                         strip_channel(t),
                         shown_name(t));
    if (wrote < 0 || n + wrote >= cap) return -1;
    n += wrote;
  }
  {
    int wrote = snprintf(dst + n, (size_t)(cap - n), "heap %d\n", heap_bytes);
    if (wrote < 0 || n + wrote >= cap) return -1;
    n += wrote;
  }
  return n;
}
