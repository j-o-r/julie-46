#include "midi_router.h"
#include "edit.h"
#include "engine.h"
#include "patch.h"
#include "strip.h"
#include "juno_abi.h"

/* Every synth on this channel. A controller edits all of them together. */
static void cc_to_strips(int channel, int cc, int value) {
  int track;
  for (track = 0; track < APP_SYNTH_TRACKS; track++) {
    if (strip_channel(track) == channel && edit_apply_cc(track, cc, value) && cc != 1)
      patch_touch(track);
  }
}

/* Pitch bend is ±2 semitones, the same span julie-166 uses. */
static void bend_to_strips(int channel, int raw) {
  int track;
  float semi = ((float)raw - 8192.0f) * (2.0f / 8192.0f);
  for (track = 0; track < APP_SYNTH_TRACKS; track++) {
    if (strip_channel(track) == channel)
      juno_abi_set_bend(track, semi);
  }
}

void midi_router_message(const unsigned char msg[3]) {
  int status, channel, note, vel;
  if (!msg) return;
  status = msg[0] & 0xf0;
  channel = (msg[0] & 0x0f) + 1;
  note = msg[1] & 0x7f;
  vel = msg[2] & 0x7f;
  if (status == 0xc0) {
    int track = strip_for_channel(channel);
    if (track >= 0) patch_load(track, note);
    return;
  }
  if (status == 0xb0) {
    cc_to_strips(channel, note, vel);
    return;
  }
  if (status == 0xe0) {
    bend_to_strips(channel, note | (vel << 7));
    return;
  }
  if (status != 0x90 && status != 0x80) return;
  if (status == 0x80) vel = 0;
  if (vel <= 0) juno_abi_note_off(channel, note);
  else juno_abi_note_on(channel, note, (float)vel / 127.0f);
}
