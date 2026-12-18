#include "instrument.h"
#include "audio_output.h"
#include "engine.h"
#include "strip.h"
#include "juno_abi.h"

int instrument_init(void) {
  int track, rc;
  rc = juno_abi_init_budget((float)APP_SR, APP_SYNTH_TRACKS, APP_BLOCK,
                            APP_DELAY_MAX_S, 0, 1);
  if (rc != 0) return rc;
  for (track = 0; track < APP_SYNTH_TRACKS; track++) strip_set_dco(track);
  return 0;
}

void instrument_shutdown(void) { juno_abi_shutdown(); }

void instrument_panic(void) { juno_abi_panic(); }

int instrument_heap_bytes(void) { return (int)juno_abi_heap_bytes(); }

void instrument_note(int track, int note, int velocity) {
  if (track >= 0 && track < APP_SYNTH_TRACKS) strip_note(track, note, velocity);
}

APP_DSP_CODE void instrument_render(int32_t *interleaved, int frames) {
  int off = 0;
  if (!interleaved || frames <= 0) return;
  while (off < frames) {
    int n = frames - off;
    const float *L;
    const float *R;
    if (n > APP_BLOCK) n = APP_BLOCK;
    if (n % 16 != 0) n -= n % 16;
    if (n <= 0) break;
    if (juno_abi_render(n) != 0) {
      int i;
      for (i = 0; i < n * 2; i++) interleaved[off * 2 + i] = 0;
    } else {
      L = juno_abi_out_l();
      R = juno_abi_out_r();
      audio_output_mix(L, R, n, interleaved + off * 2);
    }
    off += n;
  }
}
