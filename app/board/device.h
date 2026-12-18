/* Device board. Not linked into the host build.
 *
 * device/ is the fm1-base app. Its app_render fills the audio half by
 * calling instrument_render. The board is ../fm1-base (MPL-2.0) on
 * felucca-bsp, pinned in device/PIN, not copied into this tree.
 */
#ifndef JULIE46_DEVICE_H
#define JULIE46_DEVICE_H

#include "instrument.h"

#include <stdint.h>

/* half points at the free ALNK0 half: N stereo Q23 frames. */
static inline void device_fill_half(int32_t *half, int frames) {
  instrument_render(half, frames);
}

#endif
