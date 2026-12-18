#ifndef JULIE46_INSTRUMENT_H
#define JULIE46_INSTRUMENT_H

#include "engine.h"

#include <stdint.h>

/* Two DCO strips, each with a 500 ms delay, and one shared reverb.
 * Render is 128-frame blocks of interleaved Q23. */
int instrument_init(void);
void instrument_shutdown(void);
APP_DSP_CODE void instrument_render(int32_t *interleaved, int frames);
int instrument_heap_bytes(void);
void instrument_note(int track, int note, int velocity);
void instrument_panic(void);

#endif
