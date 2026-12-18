#include "host.h"
#include "engine.h"
#include "instrument.h"
#include "screen.h"

#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int write_wav(const char *path, const int16_t *pcm, int frames) {
  FILE *f;
  uint32_t data_bytes = (uint32_t)frames * 4u;
  uint32_t riff = 36u + data_bytes;
  uint16_t audio_format = 1, channels = 2, bits = 16;
  uint32_t rate = APP_SR, byte_rate = rate * 4u;
  uint16_t block = 4;
  if (!path || !pcm || frames <= 0) return -1;
  f = fopen(path, "wb");
  if (!f) return -1;
  fwrite("RIFF", 1, 4, f);
  fwrite(&riff, 4, 1, f);
  fwrite("WAVEfmt ", 1, 8, f);
  {
    uint32_t fmt = 16;
    fwrite(&fmt, 4, 1, f);
  }
  fwrite(&audio_format, 2, 1, f);
  fwrite(&channels, 2, 1, f);
  fwrite(&rate, 4, 1, f);
  fwrite(&byte_rate, 4, 1, f);
  fwrite(&block, 2, 1, f);
  fwrite(&bits, 2, 1, f);
  fwrite("data", 1, 4, f);
  fwrite(&data_bytes, 4, 1, f);
  fwrite(pcm, 2, (size_t)frames * 2u, f);
  fclose(f);
  return 0;
}

int host_demo(const char *path) {
  enum { BLOCKS = (APP_SR / APP_BLOCK) };
  int32_t q23[APP_BLOCK * 2];
  int16_t *pcm;
  char text[512];
  int b, i, peak = 0;
  if (instrument_init() != 0) return -1;
  pcm = (int16_t *)calloc((size_t)BLOCKS * APP_BLOCK * 2u, sizeof(int16_t));
  if (!pcm) return -1;
  instrument_note(0, 60, 100);
  instrument_note(0, 64, 90);
  instrument_note(0, 67, 90);
  instrument_note(1, 55, 100);
  for (b = 0; b < BLOCKS; b++) {
    instrument_render(q23, APP_BLOCK);
    for (i = 0; i < APP_BLOCK * 2; i++) {
      int s = q23[i] >> 8;
      if (s > 32767) s = 32767;
      if (s < -32768) s = -32768;
      if (s > peak) peak = s;
      if (-s > peak) peak = -s;
      pcm[(size_t)b * APP_BLOCK * 2u + (size_t)i] = (int16_t)s;
    }
  }
  if (screen_draw(text, (int)sizeof text, instrument_heap_bytes()) < 0) {
    free(pcm);
    instrument_shutdown();
    return -1;
  }
  fputs(text, stdout);
  printf("peak %d\n", peak);
  if (write_wav(path, pcm, BLOCKS * APP_BLOCK) != 0) {
    free(pcm);
    instrument_shutdown();
    return -1;
  }
  free(pcm);
  instrument_shutdown();
  return peak > 0 ? 0 : -1;
}
