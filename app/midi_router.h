#ifndef JULIE46_MIDI_ROUTER_H
#define JULIE46_MIDI_ROUTER_H

/* Three-byte MIDI. A note plays every synth whose channel is the
 * message's channel. A program change loads that slot into the first
 * synth on the channel. */
void midi_router_message(const unsigned char msg[3]);

#endif
