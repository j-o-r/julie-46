#include "strip.h"
#include "engine.h"
#include "juno_abi.h"
#include "juno_state.h"

static int track_ok(int track) {
  return track >= 0 && track < APP_SYNTH_TRACKS;
}

void strip_set_dco(int track) {
  if (track < 0 || track >= APP_SYNTH_TRACKS) return;
  juno_abi_set_strip_source(track, JUNO_ABI_SOURCE_DCO);
}

int strip_is_dco(int track) {
  if (!track_ok(track)) return 0;
  return juno_abi_get_strip_source(track) == JUNO_ABI_SOURCE_DCO;
}

int strip_set_enabled(int track, int on) {
  if (!track_ok(track)) return -1;
  juno_abi_set_strip_enabled(track, on ? 1 : 0);
  return 0;
}

int strip_enabled(int track) {
  if (!track_ok(track)) return 0;
  return juno_abi_get_patch_field(track, JUNO_PATCH_ENABLED) >= 0.5f;
}

int strip_set_channel(int track, int channel) {
  if (!track_ok(track) || channel < 1 || channel > 16) return -1;
  juno_abi_set_midi_channel(track, channel);
  return 0;
}

int strip_channel(int track) {
  float c;
  if (!track_ok(track)) return 0;
  c = juno_abi_get_patch_field(track, JUNO_PATCH_MIDI_CHANNEL);
  return (int)(c + 0.5f);
}

int strip_for_channel(int channel) {
  int track;
  if (channel < 1 || channel > 16) return -1;
  for (track = 0; track < APP_SYNTH_TRACKS; track++) {
    if (strip_channel(track) == channel) return track;
  }
  return -1;
}

void strip_note(int track, int note, int velocity) {
  float v;
  int channel;
  if (!track_ok(track)) return;
  if (note < 0 || note > 127) return;
  channel = strip_channel(track);
  if (channel < 1) return;
  if (velocity <= 0) {
    juno_abi_note_off(channel, note);
    return;
  }
  if (velocity > 127) velocity = 127;
  v = (float)velocity / 127.0f;
  juno_abi_note_on(channel, note, v);
}
