#include "audio_output.h"
#include "engine.h"

static float g_gain = 0.25f;

void audio_output_set_gain(float gain) {
  if (gain < 0.0f) gain = 0.0f;
  if (gain > 4.0f) gain = 4.0f;
  g_gain = gain;
}

static int32_t to_q23(float x) {
  x *= g_gain;
  if (x > 1.0f) x = 1.0f;
  if (x < -1.0f) x = -1.0f;
  return (int32_t)(x * 8388607.0f);
}

APP_DSP_CODE void audio_output_mix(const float *left, const float *right, int frames,
                      int32_t *interleaved) {
  int i;
  if (!left || !right || !interleaved || frames <= 0) return;
  for (i = 0; i < frames; i++) {
    interleaved[2 * i] = to_q23(left[i]);
    interleaved[2 * i + 1] = to_q23(right[i]);
  }
}
