#ifndef JULIE46_EDIT_H
#define JULIE46_EDIT_H

/* One track's parameters, in the same groups as julie-166.
 * A page holds up to four controls, one for each FM-1 knob.
 * CC numbers are the same map: the message's channel picks every
 * strip on that channel. */

#define EDIT_SLOTS 4

enum { EDIT_PARAM = 0, EDIT_PATCH = 1, EDIT_MASTER = 2 };

int edit_pages(void);
const char *edit_group_name(int page);
int edit_slot(int page, int slot, int *src, int *index, const char **name);

/* The master bus. One set for the whole instrument, not one per track. */
int edit_bus_pages(void);
const char *edit_bus_group(int page);
int edit_bus_slot(int page, int slot, int *src, int *index, const char **name);
float edit_bus_value(int page, int slot);
void edit_bus_nudge(int page, int slot, int detents);

/* 1 when the CC is in the map. value is 0..127. */
int edit_apply_cc(int track, int cc, int value);

/* One encoder detent steps the control. Enums move by one option. */
void edit_nudge(int track, int page, int slot, int detents);

float edit_value(int track, int page, int slot);
void edit_format(int src, int index, float value, char *out, int cap);

/* The CC that sets this control, or -1 when MIDI does not move it. */
int edit_cc(int src, int index);

#endif
