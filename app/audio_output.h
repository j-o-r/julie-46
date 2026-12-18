#ifndef JULIE46_AUDIO_OUTPUT_H
#define JULIE46_AUDIO_OUTPUT_H

#include "engine.h"

#include <stdint.h>

/* Stereo signed Q23, interleaved. Gain is applied, then the sample is
 * clipped. Full scale is 0x007FFFFF. */
void audio_output_set_gain(float gain);
APP_DSP_CODE void audio_output_mix(const float *left, const float *right, int frames,
                                  int32_t *interleaved);

#endif
