#ifndef JULIE46_STRIP_H
#define JULIE46_STRIP_H

/* Track 0..1. The voice is the DCO: saw, pulse, sub, noise, filter,
 * envelope. note is MIDI. velocity 0 releases. A disabled track takes
 * no new notes. The channel is that track's, 1..16. */
void strip_note(int track, int note, int velocity);
void strip_set_dco(int track);
int strip_is_dco(int track);
int strip_set_enabled(int track, int on);
int strip_enabled(int track);
int strip_set_channel(int track, int channel);
int strip_channel(int track);
int strip_for_channel(int channel);

#endif
