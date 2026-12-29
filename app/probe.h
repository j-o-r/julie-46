/* SPDX-License-Identifier: MPL-2.0 */
#ifndef JULIE46_PROBE_H
#define JULIE46_PROBE_H
#include <stdint.h>

/*  The watchdog probe: see probe.c. A few calls in the render and a frame,
 *  and a SysEx readout (F0 7D 4C 50 F7) of what was going on when the FM-1
 *  reset itself last time. */

void probe_boot(void);                          /* app_init: count this boot, keep the last record */
void probe_render(uint32_t msgs, uint32_t us);  /* app_render: messages dispatched, ticks it took */
void probe_frame(uint32_t us);                  /* app_frame: its ticks */
void probe_input(uint32_t us);                  /* input(): its ticks (the stage the watchdog names) */
void probe_save(uint32_t us);                   /* master_save(): its ticks (a flash write) */
void probe_redraw(uint32_t us);                 /* draw(): its ticks */
int probe_sysex(const uint8_t *p, uint32_t n);  /* app_sysex: the readout and its clear */

#endif
