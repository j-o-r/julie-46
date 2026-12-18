/* juno_abi.h — host boundary for the two-track DCO.
 *
 * One engine, two strips, no sample player and no drum pads. Allocation
 * happens in init. Render does not allocate. */
#ifndef JUNO_ABI_H
#define JUNO_ABI_H

#include <stddef.h>
#include <stdint.h>
#include "juno.h"

#ifdef __cplusplus
extern "C" {
#endif

#define JUNO_ABI_VERSION 2

enum {
  JUNO_ABI_SOURCE_DCO = 0,
  JUNO_ABI_SOURCE_SAMPLE = 1,
  JUNO_ABI_SOURCE_STREAM = 2
};

enum {
  JUNO_ABI_ERR_ARGUMENT = -1,
  JUNO_ABI_ERR_UNSUPPORTED = -2,
  JUNO_ABI_ERR_STATE = -3,
  JUNO_ABI_ERR_FULL = -4,
  JUNO_ABI_ERR_HANDLE = -5
};

int  juno_abi_init(float sr, int nstrips, int maxblock);
/*  delay_max_s > 0 shortens every strip's delay line. stream is ignored.
 *  reverb == 0 leaves the shared tank unallocated. */
int  juno_abi_init_budget(float sr, int nstrips, int maxblock,
                          float delay_max_s, int stream, int reverb);
size_t juno_abi_heap_bytes(void);
int  juno_abi_max_block(void);

/*  Velocity 0 releases the note. A note-on that is still a note-on is
 *  1/127..1. */
void juno_abi_note_on(int channel, int note, float velocity);
void juno_abi_note_off(int channel, int note);
void juno_abi_all_notes_off(void);
void juno_abi_panic(void);

void juno_abi_set_mod_wheel(int strip, float value);
void juno_abi_set_bend(int strip, float semitones);
void juno_abi_set_param(int strip, int param, float value);
float juno_abi_get_param(int strip, int param);

/*  Only DCO is accepted. SAMPLE and STREAM return JUNO_ABI_ERR_UNSUPPORTED
 *  and leave the strip on the DCO. */
int juno_abi_set_strip_source(int strip, int source);
int juno_abi_get_strip_source(int strip);

void juno_abi_set_strip_level(int strip, float level);
void juno_abi_set_strip_pan(int strip, float pan);
void juno_abi_set_strip_enabled(int strip, int enabled);
void juno_abi_set_midi_channel(int strip, int channel);

int         juno_abi_patch_field_count(void);
const char *juno_abi_patch_field_name(int f);
float       juno_abi_patch_field_default(int strip, int f);
int         juno_abi_set_patch_field(int strip, int f, float value);
float       juno_abi_get_patch_field(int strip, int f);

/*  A program change never touches the master. A stored source other than
 *  DCO is recalled as the DCO, so an older patch still loads. */
int juno_abi_program_change(int strip, const float *params, const float *patch);

int         juno_abi_master_field_count(void);
const char *juno_abi_master_field_name(int f);
float       juno_abi_master_field_default(int f);
int         juno_abi_set_master_field(int f, float value);
float       juno_abi_get_master_field(int f);

void juno_abi_set_master_ceiling(float ceiling);
void juno_abi_set_compressor(int on, float threshold, float ratio,
                             float attack_s, float release_s, float makeup,
                             float knee_db);
void juno_abi_set_master_out_gain(float gain);
void juno_abi_set_master_tape(float amount, float tone);

/*  The transport: wow and flutter for the whole device. `depth` is the peak
 *  pitch deviation as a fraction (0.0015 = 2.6 cents, standard for tape).
 *  depth 0 bypasses exactly. Not patch state and not on the panel: the device
 *  app draws it per boot so that no two switches-on sound identical.      */
void juno_abi_set_master_drift(float depth, float wow_hz, float flutter_hz);

int juno_abi_render(int n);
float *juno_abi_out_l(void);
float *juno_abi_out_r(void);

int         juno_abi_param_count(void);
const char *juno_abi_param_name(int param);
float       juno_abi_param_default(int param);

int juno_abi_any_active(void);
const JunoEngine *juno_abi_strip_engine(int strip);
void juno_abi_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* JUNO_ABI_H */
