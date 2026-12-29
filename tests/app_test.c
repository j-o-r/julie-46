#include "audio_output.h"
#include "ble.h"
#include "edit.h"
#include "engine.h"
#include "instrument.h"
#include "juno_abi.h"
#include "juno_params.h"
#include "juno_state.h"
#include "midi_router.h"
#include "patch.h"
#include "screen.h"
#include "strip.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

static int pass = 0, fail = 0;
static void check(const char *n, int c) {
  if (c) { pass++; printf("  PASS  %s\n", n); }
  else   { fail++; printf("  FAIL  %s\n", n); }
}

static int find_slot(const char *group, const char *name, int *page, int *slot) {
  int p, s;
  for (p = 0; p < edit_pages(); p++) {
    if (strcmp(edit_group_name(p), group) != 0) continue;
    for (s = 0; s < EDIT_SLOTS; s++) {
      int src, index;
      const char *n;
      if (!edit_slot(p, s, &src, &index, &n)) continue;
      if (strcmp(n, name) == 0) {
        *page = p;
        *slot = s;
        return 1;
      }
    }
  }
  return 0;
}

static double energy(const int32_t *q, int n) {
  double e = 0.0;
  int i;
  for (i = 0; i < n; i++) e += (double)q[i] * (double)q[i];
  return e;
}

int main(void) {
  int32_t q[APP_BLOCK * 2];
  int32_t clipped[2];
  float one[1];
  char text[256];
  unsigned char msg[3];
  int i;

  one[0] = 2.0f;
  audio_output_set_gain(1.0f);
  audio_output_mix(one, one, 1, clipped);
  check("a hot sample clips to Q23", clipped[0] == 8388607);
  one[0] = -2.0f;
  audio_output_mix(one, one, 1, clipped);
  check("a cold sample clips to Q23", clipped[0] == -8388607);
  audio_output_set_gain(0.25f);

  check("device-shaped init", instrument_init() == 0);
  check("each synth is a DCO", strip_is_dco(0) && strip_is_dco(1));
  check("two strips fit in 512 KiB",
        instrument_heap_bytes() > 0 &&
        instrument_heap_bytes() < 512 * 1024);
  check("screen names the two tracks",
        screen_draw(text, (int)sizeof text, instrument_heap_bytes()) > 0 &&
        strstr(text, ">1") && strstr(text, "ch 1") &&
        strstr(text, "dco") && strstr(text, "ch 2") &&
        !strstr(text, "ch 10"));

  memset(q, 0, sizeof q);
  instrument_note(0, 60, 100);
  instrument_render(q, APP_BLOCK);
  check("track 1 sounds", energy(q, APP_BLOCK * 2) > 0.0);

  instrument_panic();
  juno_abi_set_strip_enabled(0, 0);
  memset(q, 0, sizeof q);
  instrument_note(0, 60, 100);
  instrument_render(q, APP_BLOCK);
  check("a disabled strip stays quiet", energy(q, APP_BLOCK * 2) == 0.0);
  memset(q, 0, sizeof q);
  msg[0] = 0x91; msg[1] = 67; msg[2] = 110;
  midi_router_message(msg);
  instrument_render(q, APP_BLOCK);
  check("channel 2 is its own track", energy(q, APP_BLOCK * 2) > 0.0);
  msg[2] = 0;
  midi_router_message(msg);
  juno_abi_set_strip_enabled(0, 1);
  instrument_panic();

  check("home starts on track 1", screen_focus() == 0);
  screen_move(1);
  check("the encoder selects the next track", screen_focus() == 1);
  screen_move(10);
  check("the encoder stops on the second track", screen_focus() == 1);
  screen_move(-10);
  check("the encoder stops on the first track", screen_focus() == 0);
  check("a row can be selected", screen_select(1) == 0 && screen_focus() == 1);
  check("a third row is refused", screen_select(2) != 0 && screen_focus() == 1);
  check("the home page marks that row",
        screen_draw(text, (int)sizeof text, instrument_heap_bytes()) > 0 &&
        strstr(text, ">2"));
  screen_select(0);

  check("a track can be disabled", strip_set_enabled(1, 0) == 0 && !strip_enabled(1));
  instrument_panic();
  memset(q, 0, sizeof q);
  instrument_note(1, 60, 110);
  instrument_render(q, APP_BLOCK);
  check("a disabled track stays quiet", energy(q, APP_BLOCK * 2) == 0.0);
  check("a track can be enabled", strip_set_enabled(1, 1) == 0 && strip_enabled(1));
  memset(q, 0, sizeof q);
  instrument_note(1, 60, 110);
  instrument_render(q, APP_BLOCK);
  check("the enabled track sounds", energy(q, APP_BLOCK * 2) > 0.0);
  instrument_panic();

  check("channel 0 is refused",
        strip_set_channel(0, 0) != 0 && strip_channel(0) == 1);
  check("channel 17 is refused",
        strip_set_channel(0, 17) != 0 && strip_channel(0) == 1);

  remove("build/patchwork/0.patch");
  remove("build/patchwork/1.patch");
  remove("build/patchwork/2.patch");
  remove("build/patchwork/3.patch");
  remove("build/patchwork/4.patch");
  remove("build/patchwork/40.patch");
  check("the patch directory is ready", patches_init("build/patchwork") == 0);
  check("five factory patches are named",
        patch_used(0) && strcmp(patch_slot_name(0), "bass") == 0 &&
        patch_used(1) && strcmp(patch_slot_name(1), "warm pad") == 0 &&
        patch_used(2) && strcmp(patch_slot_name(2), "plucked") == 0 &&
        patch_used(3) && strcmp(patch_slot_name(3), "vince's lead") == 0 &&
        patch_used(4) && strcmp(patch_slot_name(4), "fantasy BD") == 0);
  check("bass loads the sub voice",
        patch_load(0, 0) == 0 &&
        juno_abi_get_param(0, JUNO_SUB) > 0.8f &&
        juno_abi_get_param(0, JUNO_POLYPHONY) < 0.05f &&
        strcmp(patch_name(0), "bass") == 0);
  check("the pad is slow and wide",
        patch_load(0, 1) == 0 &&
        juno_abi_get_param(0, JUNO_ATTACK) > 0.6f &&
        juno_abi_get_param(0, JUNO_CHORUS) > 2.5f);
  check("the pluck does not sustain",
        patch_load(0, 2) == 0 &&
        juno_abi_get_param(0, JUNO_SUSTAIN) < 0.05f);
  check("the lead glides on one note",
        patch_load(0, 3) == 0 &&
        juno_abi_get_param(0, JUNO_GLIDE) > 0.2f &&
        juno_abi_get_param(0, JUNO_POLYPHONY) < 0.05f &&
        juno_abi_get_param(0, JUNO_CHORUS) > 1.5f &&
        juno_abi_get_param(0, JUNO_CHORUS) < 2.5f);
  check("the drum is a sine with a pitch drop",
        patch_load(0, 4) == 0 &&
        juno_abi_get_param(0, JUNO_SINE) > 0.9f &&
        juno_abi_get_param(0, JUNO_PITCH_ENV) > 0.4f &&
        juno_abi_get_param(0, JUNO_SUSTAIN) < 0.05f);
  check("a free slot has no name", !patch_used(40) &&
        strcmp(patch_slot_name(40), "free") == 0);
  for (i = 0; i < JUNO_NPARAMS; i++)
    juno_abi_set_param(0, i, juno_abi_param_default(i));
  check("a synth can be named", patch_set_name(0, "Lead") == 0);
  check("a broken name is refused", patch_set_name(0, "bad\nname") != 0 &&
        strcmp(patch_name(0), "Lead") == 0);
  juno_abi_set_param(0, JUNO_SAW, 0.25f);
  msg[0] = 0xb0; msg[1] = 92; msg[2] = 47;
  midi_router_message(msg);
  msg[0] = 0xb0; msg[1] = 95; msg[2] = 88;
  midi_router_message(msg);
  check("the voice can be saved", patch_save(0, 2) == 0 && patch_used(2) &&
        patch_current(0) == 2 && !patch_dirty(0));
  patch_touch(0);
  check("an edit marks the voice", patch_dirty(0));
  check("the slot keeps the name", strcmp(patch_slot_name(2), "Lead") == 0);
  juno_abi_set_param(0, JUNO_SAW, 1.0f);
  juno_abi_set_param(0, JUNO_DELAY_TIME, 0.0f);
  juno_abi_set_param(0, JUNO_REVERB, 0.0f);
  juno_abi_set_master_field(JUNO_MASTER_REV_DECAY, 0.25f);
  check("the track can move to channel 8", strip_set_channel(0, 8) == 0);
  check("load restores the voice and keeps the channel",
        patch_load(0, 2) == 0 &&
        juno_abi_get_param(0, JUNO_SAW) > 0.24f &&
        juno_abi_get_param(0, JUNO_SAW) < 0.26f &&
        strip_channel(0) == 8 &&
        strcmp(patch_name(0), "Lead") == 0 &&
        patch_current(0) == 2 && !patch_dirty(0));
  check("CC 92 send is recalled, global decay is not",
        juno_abi_get_param(0, JUNO_REVERB) == 47.0f / 127.0f &&
        juno_abi_get_master_field(JUNO_MASTER_REV_DECAY) == 0.25f);
  check("CC 95 delay time survives a patch save and reload",
        juno_abi_get_param(0, JUNO_DELAY_TIME) == 88.0f / 127.0f);
  check("another track keeps its own channel",
        patch_load(1, 2) == 0 &&
        strip_channel(1) == 2 &&
        juno_abi_get_param(1, JUNO_SAW) > 0.24f &&
        juno_abi_get_param(1, JUNO_SAW) < 0.26f);
  check("a free slot loads the init voice",
        patch_load(0, 40) == 0 &&
        !patch_used(40) &&
        juno_abi_get_param(0, JUNO_SAW) > 0.99f &&
        strip_channel(0) == 8 && patch_current(0) == 40);
  juno_abi_set_param(0, JUNO_SAW, 1.0f);
  msg[0] = 0xc7; msg[1] = 2; msg[2] = 0;
  midi_router_message(msg);
  check("a program change loads that slot",
        juno_abi_get_param(0, JUNO_SAW) > 0.24f &&
        juno_abi_get_param(0, JUNO_SAW) < 0.26f &&
        strip_channel(0) == 8 && patch_current(0) == 2 && !patch_dirty(0));

  instrument_panic();
  memset(q, 0, sizeof q);
  msg[0] = 0x90; msg[1] = 60; msg[2] = 100;
  midi_router_message(msg);
  instrument_render(q, APP_BLOCK);
  check("channel 1 reaches no synth", energy(q, APP_BLOCK * 2) == 0.0);
  msg[0] = 0x80; msg[1] = 60; msg[2] = 0;
  midi_router_message(msg);
  memset(q, 0, sizeof q);
  msg[0] = 0x97; msg[1] = 60; msg[2] = 100;
  midi_router_message(msg);
  instrument_render(q, APP_BLOCK);
  check("channel 8 plays that track", energy(q, APP_BLOCK * 2) > 0.0);

  {
    int src, index, page, slot;
    const char *name;
    float saw;
    check("the edit screen starts with the track",
          edit_pages() == 13 &&
          strcmp(edit_group_name(0), "TRACK") == 0 &&
          edit_slot(0, 0, &src, &index, &name) &&
          src == EDIT_PATCH && index == JUNO_PATCH_ENABLED &&
          strcmp(name, "Enable") == 0 &&
          edit_slot(0, 1, &src, &index, &name) &&
          index == JUNO_PATCH_MIDI_CHANNEL &&
          edit_slot(0, 2, &src, &index, &name) &&
          index == JUNO_PATCH_LEVEL &&
          !edit_slot(0, 3, 0, 0, 0));
    check("the voice is grouped like julie-166",
          find_slot("DCO", "Saw", &page, &slot) &&
          find_slot("ENV", "Attack", &page, &slot) &&
          find_slot("VCF", "Cutoff", &page, &slot) &&
          find_slot("LFO", "Rate", &page, &slot) &&
          find_slot("MW", "Pitch", &page, &slot) &&
          find_slot("FX", "Chorus", &page, &slot) &&
          find_slot("FX", "Rev Send", &page, &slot) && slot == 1 &&
          !edit_slot(page, 2, NULL, NULL, NULL) &&
          find_slot("DELAY", "Time", &page, &slot) &&
          find_slot("PERF", "Glide", &page, &slot) &&
          find_slot("PERF", "Level", &page, &slot));
    check("a full page holds four controls",
          find_slot("DCO", "Saw", &page, &slot) && slot == 0 &&
          edit_slot(page, 1, &src, &index, &name) && strcmp(name, "Pulse") == 0 &&
          edit_slot(page, 2, &src, &index, &name) && strcmp(name, "Sub") == 0 &&
          edit_slot(page, 3, &src, &index, &name) && strcmp(name, "Sine") == 0 &&
          find_slot("LFO", "Rate", &page, &slot) && slot == 0 &&
          edit_slot(page, 3, &src, &index, &name) && strcmp(name, "to VCF") == 0 &&
          find_slot("PERF", "Level", &page, &slot) && slot == 3);
    check("a row names the CC that moves it",
          edit_cc(EDIT_PARAM, JUNO_SAW) == 80 &&
          edit_cc(EDIT_PARAM, JUNO_CUTOFF) == 74 &&
          edit_cc(EDIT_PARAM, JUNO_CHORUS) == 91 &&
          edit_cc(EDIT_PARAM, JUNO_REVERB) == 92 &&
          edit_cc(EDIT_PARAM, JUNO_VOLUME) == 7 &&
          edit_cc(EDIT_PATCH, JUNO_PATCH_PAN) == 89 &&
          edit_cc(EDIT_PARAM, JUNO_SINE) == 98 &&
          edit_cc(EDIT_PATCH, JUNO_PATCH_ENABLED) < 0 &&
          edit_cc(EDIT_PATCH, JUNO_PATCH_LEVEL) < 0);
    {
      float before, after;
      check("the master bus is its own pages",
            edit_bus_pages() == 5 &&
            strcmp(edit_bus_group(0), "MASTER") == 0 &&
            edit_bus_slot(0, 0, &src, &index, &name) &&
            index == JUNO_MASTER_CEILING && strcmp(name, "Ceiling") == 0 &&
            edit_bus_slot(0, 1, &src, &index, &name) &&
            index == JUNO_MASTER_OUT_GAIN &&
            edit_bus_slot(1, 0, &src, &index, &name) &&
            index == JUNO_MASTER_COMP_ON &&
            edit_bus_slot(2, 2, &src, &index, &name) &&
            index == JUNO_MASTER_COMP_KNEE);
      before = juno_abi_get_master_field(JUNO_MASTER_OUT_GAIN);
      edit_bus_nudge(0, 1, 16);
      after = juno_abi_get_master_field(JUNO_MASTER_OUT_GAIN);
      check("a master knob moves the trim", after > before + 0.9f && after < before + 1.1f);
      juno_abi_set_master_field(JUNO_MASTER_OUT_GAIN, before);
      edit_bus_nudge(1, 0, 1);
      check("the compressor can be switched on",
            juno_abi_get_master_field(JUNO_MASTER_COMP_ON) > 0.5f);
      edit_bus_nudge(1, 0, -1);
      check("the compressor can be switched off",
            juno_abi_get_master_field(JUNO_MASTER_COMP_ON) < 0.5f);
    }
    {
      /*  The Bluetooth page, last on the bus: words, not a float, and its
       *  knobs act at once. Without Bluetooth (this host build) the words
       *  are the page's own, and the on/off setting still keeps. */
      int bp = edit_bus_ble_page(), s, idx;
      const char *nm;
      char w[24];
      check("the bus has a BLE page",
            bp == edit_bus_pages() - 1 && bp >= 0 &&
            edit_bus_is_ble(bp) &&
            strcmp(edit_bus_group(bp), "BLE") == 0 &&
            !edit_bus_is_ble(0));
      check("its four controls are words not floats",
            edit_bus_slot(bp, 0, &s, &idx, &nm) && s == EDIT_BLE && idx == BLE_K_SWITCH &&
            strcmp(nm, "Bluetooth") == 0 &&
            edit_bus_slot(bp, 1, &s, &idx, &nm) && idx == BLE_K_DEVICE &&
            strcmp(nm, "Device") == 0 &&
            edit_bus_slot(bp, 2, &s, &idx, &nm) && idx == BLE_K_LINK &&
            strcmp(nm, "Link") == 0 &&
            edit_bus_slot(bp, 3, &s, &idx, &nm) && idx == BLE_K_STATUS &&
            strcmp(nm, "Status") == 0);
      edit_format(EDIT_BLE, BLE_K_SWITCH, 0.0f, w, (int)sizeof w);
      check("a BLE slot reads as a word",
            edit_bus_value(bp, 0) == 0.0f &&
            strcmp(w, "ON") == 0);    /* (the default; a build without Bluetooth has no radio to be off) */
      edit_format(EDIT_BLE, BLE_K_STATUS, 0.0f, w, (int)sizeof w);
      check("the BLE status word without Bluetooth", strcmp(w, "NO BLE") == 0);
      check("no passkey waits without Bluetooth",
            ble_page_passkey(w, (int)sizeof w) == 0);
    }
    check("saw has a page", find_slot("DCO", "Saw", &page, &slot));
    juno_abi_set_param(0, JUNO_SAW, 1.0f);
    edit_nudge(0, page, slot, -32);
    saw = juno_abi_get_param(0, JUNO_SAW);
    check("a knob steps the control", saw > 0.49f && saw < 0.51f);
  }
  juno_abi_set_param(0, JUNO_CUTOFF, 1.0f);
  juno_abi_set_param(1, JUNO_CUTOFF, 1.0f);
  msg[0] = 0xb7; msg[1] = 74; msg[2] = 0;
  midi_router_message(msg);
  check("CC 74 sets cutoff on that channel",
        juno_abi_get_param(0, JUNO_CUTOFF) < 0.001f && patch_dirty(0) &&
        !patch_dirty(1));
  check("a strip on another channel keeps cutoff",
        juno_abi_get_param(1, JUNO_CUTOFF) > 0.99f);
  check("track 2 can share the channel", strip_set_channel(1, 8) == 0);
  juno_abi_set_param(0, JUNO_CUTOFF, 0.0f);
  juno_abi_set_param(1, JUNO_CUTOFF, 0.0f);
  msg[2] = 64;
  midi_router_message(msg);
  check("CC reaches every strip on the channel",
        juno_abi_get_param(0, JUNO_CUTOFF) > 0.49f &&
        juno_abi_get_param(0, JUNO_CUTOFF) < 0.52f &&
        juno_abi_get_param(1, JUNO_CUTOFF) > 0.49f &&
        juno_abi_get_param(1, JUNO_CUTOFF) < 0.52f);
  msg[1] = 91; msg[2] = 127;
  midi_router_message(msg);
  check("CC 91 sets the chorus mode",
        juno_abi_get_param(0, JUNO_CHORUS) > 2.5f &&
        juno_abi_get_param(1, JUNO_CHORUS) > 2.5f);
  msg[1] = 92; msg[2] = 127;
  midi_router_message(msg);
  check("CC 92 sets both sends on a shared channel",
        juno_abi_get_param(0, JUNO_REVERB) > 0.99f &&
        juno_abi_get_param(1, JUNO_REVERB) > 0.99f);
  msg[1] = 98; msg[2] = 127;
  midi_router_message(msg);
  check("CC 98 sets the sine level",
        juno_abi_get_param(0, JUNO_SINE) > 0.99f &&
        juno_abi_get_param(1, JUNO_SINE) > 0.99f);
  msg[1] = 89; msg[2] = 0;
  midi_router_message(msg);
  check("CC 89 sets pan",
        juno_abi_get_patch_field(0, JUNO_PATCH_PAN) < -0.99f &&
        juno_abi_get_patch_field(1, JUNO_PATCH_PAN) < -0.99f);
  msg[1] = 1; msg[2] = 64;
  midi_router_message(msg);
  check("CC 1 is the mod wheel", edit_apply_cc(0, 1, 64) == 1);
  check("an unmapped CC leaves the voice",
        edit_apply_cc(0, 2, 10) == 0 &&
        juno_abi_get_param(0, JUNO_CUTOFF) > 0.49f &&
        juno_abi_get_param(0, JUNO_CUTOFF) < 0.52f);
  msg[0] = 0xe7; msg[1] = 0; msg[2] = 0x40;
  midi_router_message(msg);

  instrument_panic();
  juno_abi_set_param(0, JUNO_RELEASE, 0.0f);
  juno_abi_set_param(1, JUNO_RELEASE, 0.0f);
  juno_abi_set_param(0, JUNO_CHORUS, 0.0f);
  juno_abi_set_param(1, JUNO_CHORUS, 0.0f);
  juno_abi_set_param(0, JUNO_REVERB, 0.0f);
  juno_abi_set_param(1, JUNO_REVERB, 0.0f);
  instrument_note(0, 60, 110);
  instrument_render(q, APP_BLOCK);
  instrument_note(0, 60, 0);
  for (i = 0; i < 80; i++) instrument_render(q, APP_BLOCK);
  memset(q, 0, sizeof q);
  instrument_render(q, APP_BLOCK);
  check("reverb mix 0 leaves a released note silent", energy(q, APP_BLOCK * 2) == 0.0);

  juno_abi_set_param(0, JUNO_REVERB, 1.0f);
  juno_abi_set_master_field(JUNO_MASTER_REV_DECAY, 0.8f);
  instrument_panic();
  instrument_note(0, 60, 110);
  for (i = 0; i < 4; i++) instrument_render(q, APP_BLOCK);
  instrument_note(0, 60, 0);
  for (i = 0; i < 80; i++) instrument_render(q, APP_BLOCK);
  memset(q, 0, sizeof q);
  instrument_render(q, APP_BLOCK);
  check("a raised reverb keeps a tail", energy(q, APP_BLOCK * 2) > 0.0);

  {
    static const int chord[] = { 48, 52, 55, 60, 64, 67 };
    int n, k;
    float peak = 0.0f;
    const float *L;
    juno_abi_set_master_field(JUNO_MASTER_OUT_GAIN,
                              juno_abi_master_field_default(JUNO_MASTER_OUT_GAIN));
    juno_abi_set_midi_channel(0, 1);
    juno_abi_set_midi_channel(1, 2);
    juno_abi_set_strip_pan(0, 0.0f);
    juno_abi_set_strip_pan(1, 0.0f);
    juno_abi_set_param(0, JUNO_VOLUME, 0.75f);
    juno_abi_set_param(0, JUNO_SAW, 1.0f);
    juno_abi_set_param(0, JUNO_PULSE, 0.30f);
    juno_abi_set_param(0, JUNO_CUTOFF, 1.0f);
    juno_abi_set_param(0, JUNO_CHORUS, 0.0f);
    juno_abi_set_param(0, JUNO_DELAY, 0.0f);
    juno_abi_set_param(0, JUNO_REVERB, 0.0f);
    juno_abi_set_param(0, JUNO_RELEASE, 0.40f);
    instrument_panic();
    for (n = 0; n < 6; n++) instrument_note(0, chord[n], 127);
    for (n = 0; n < 100; n++) {
      instrument_render(q, APP_BLOCK);
      L = juno_abi_out_l();
      for (k = 0; k < APP_BLOCK; k++) {
        float a = L[k] < 0.0f ? -L[k] : L[k];
        if (a > peak) peak = a;
      }
    }
    check("six note-ons stay under full scale", peak > 0.4f && peak < 0.95f);

    juno_abi_set_param(0, JUNO_REVERB, 1.0f);
    juno_abi_set_master_field(JUNO_MASTER_REV_DECAY, 0.45f);
    juno_abi_set_param(1, JUNO_REVERB, 0.0f);
    instrument_panic();
    peak = 0.0f;
    for (n = 0; n < 6; n++) instrument_note(0, chord[n], 127);
    for (n = 0; n < 200; n++) {
      instrument_render(q, APP_BLOCK);
      L = juno_abi_out_l();
      for (k = 0; k < APP_BLOCK; k++) {
        float a = L[k] < 0.0f ? -L[k] : L[k];
        if (a > peak) peak = a;
      }
    }
    check("six note-ons with reverb stay under full scale",
          peak > 0.2f && peak < 0.95f);
  }

  /*  Decay 100 used to settle several times louder than the default tail,
   *  and the safety tanh turned that pile into clipping. A 16th-note repeat
   *  for a few seconds is long enough to reach that settle. */
  {
    int period = (int)(0.125 * 44100.0 / APP_BLOCK);
    int gate = period / 2;
    int b, k, held = 0;
    float peak = 0.0f;
    const float *L;
    if (period < 2) period = 2;
    juno_abi_set_param(0, JUNO_REVERB, 1.0f);
    juno_abi_set_master_field(JUNO_MASTER_REV_DECAY, 1.0f);
    juno_abi_set_param(1, JUNO_REVERB, 0.0f);
    juno_abi_set_master_field(JUNO_MASTER_OUT_GAIN,
                              juno_abi_master_field_default(JUNO_MASTER_OUT_GAIN));
    instrument_panic();
    for (b = 0; b < (44100 / APP_BLOCK) * 4; b++) {
      int phase = b % period;
      if (!held && phase == 0) {
        instrument_note(0, 60, 110);
        held = 1;
      } else if (held && phase == gate) {
        instrument_note(0, 60, 0);
        held = 0;
      }
      instrument_render(q, APP_BLOCK);
      L = juno_abi_out_l();
      for (k = 0; k < APP_BLOCK; k++) {
        float a = L[k] < 0.0f ? -L[k] : L[k];
        if (a > peak) peak = a;
      }
    }
    check("fast repeats at full reverb decay stay under full scale",
          peak > 0.05f && peak < 0.9f);
  }

  instrument_shutdown();
  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
