#ifndef JULIE46_SCREEN_H
#define JULIE46_SCREEN_H

/* Home. Two synths stay on the page. The mark is the selected row.
 * screen_move is the home encoder: it stops at the first and last
 * synth. screen_select picks a row. */
int screen_focus(void);
void screen_move(int delta);
int screen_select(int track);

/* A text stand-in for the 240x144 panel. Returns bytes written, excluding
 * the terminator, or -1 if the buffer is too small. */
int screen_draw(char *dst, int cap, int heap_bytes);

#endif
