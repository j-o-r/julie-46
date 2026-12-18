/* juno_abi.c — one DCO engine, two strips, one shared reverb. */
#include <math.h>
#include <string.h>
#include "juno.h"
#include "juno_params.h"
#include "mixer.h"
#include "juno_abi.h"

static Mixer g_mixer;
#ifdef JULIE46_DEVICE
#define JUNO_DEV_POOL __attribute__((section(".pool")))
#define JUNO_DEV_AUDIO 128
#else
#define JUNO_DEV_POOL
#define JUNO_DEV_AUDIO 4096
#endif
static JUNO_DEV_POOL float g_outL[JUNO_DEV_AUDIO];
static JUNO_DEV_POOL float g_outR[JUNO_DEV_AUDIO];
static int g_ready = 0;
static int g_maxBlock = 0;
static float g_root[MIX_MAX_STRIPS];

static int abi_strip_ok(int strip) {
  return g_ready && strip >= 0 && strip < g_mixer.nstrips;
}

int juno_abi_init(float sr, int nstrips, int maxblock) {
  return juno_abi_init_budget(sr, nstrips, maxblock, 0.0f, 0, 1);
}

int juno_abi_init_budget(float sr, int nstrips, int maxblock,
                         float delay_max_s, int stream, int reverb) {
  int i;

  if (g_ready) juno_abi_shutdown();
  if (sr < 8000.0f || sr > 384000.0f) return -1;
  if (nstrips < 1 || nstrips > MIX_MAX_STRIPS) return -2;
  if (maxblock < 1) return -3;
  if (delay_max_s < 0.0f) return -1;
  if (maxblock > (int)(sizeof(g_outL) / sizeof(g_outL[0])))
    maxblock = (int)(sizeof(g_outL) / sizeof(g_outL[0]));
  if (mixer_init_budget(&g_mixer, sr, nstrips, maxblock, delay_max_s,
                        stream, reverb) != JUNO_OK) return -4;
  g_maxBlock = maxblock;
  g_ready = 1;
  for (i = 0; i < MIX_MAX_STRIPS; i++)
    g_root[i] = juno_patch_field_default[JUNO_PATCH_ROOT_NOTE];
  for (i = 0; i < nstrips; i++) {
    juno_engine_set_param(&g_mixer.strips[i].engine, JUNO_DELAY, 0.0f);
    juno_engine_set_param(&g_mixer.strips[i].engine, JUNO_REVERB, 0.0f);
  }
  memset(g_outL, 0, sizeof(g_outL));
  memset(g_outR, 0, sizeof(g_outR));
  return 0;
}

int juno_abi_max_block(void) { return g_maxBlock; }

size_t juno_abi_heap_bytes(void) {
  if (!g_ready) return 0;
  return mixer_heap_bytes(&g_mixer);
}

void juno_abi_note_on(int channel, int note, float velocity) {
  if (!g_ready) return;
  if (!(velocity > 0.0f)) {
    mixer_note_off(&g_mixer, channel, note);
    return;
  }
  if (velocity < JUNO_VELOCITY_MIN) velocity = JUNO_VELOCITY_MIN;
  mixer_note_on(&g_mixer, channel, note, velocity);
}

void juno_abi_note_off(int channel, int note) {
  if (!g_ready) return;
  mixer_note_off(&g_mixer, channel, note);
}

void juno_abi_all_notes_off(void) {
  int i;
  if (!g_ready) return;
  for (i = 0; i < g_mixer.nstrips; i++)
    juno_engine_all_notes_off(&g_mixer.strips[i].engine);
}

void juno_abi_panic(void) {
  if (!g_ready) return;
  mixer_panic(&g_mixer);
}

void juno_abi_set_mod_wheel(int strip, float value) {
  if (!abi_strip_ok(strip)) return;
  g_mixer.strips[strip].engine.modWheel = juno_clampf(value, 0.0f, 1.0f);
}

void juno_abi_set_bend(int strip, float semitones) {
  if (!abi_strip_ok(strip)) return;
  g_mixer.strips[strip].engine.bend = juno_clampf(semitones, -12.0f, 12.0f);
}

void juno_abi_set_param(int strip, int param, float value) {
  if (!abi_strip_ok(strip)) return;
  juno_engine_set_param(&g_mixer.strips[strip].engine, param, value);
}

float juno_abi_get_param(int strip, int param) {
  if (!abi_strip_ok(strip)) return 0.0f;
  return juno_engine_get_param(&g_mixer.strips[strip].engine, param);
}

int juno_abi_set_strip_source(int strip, int source) {
  if (!abi_strip_ok(strip)) return JUNO_ABI_ERR_STATE;
  if (source == JUNO_ABI_SOURCE_DCO) return 0;
  return JUNO_ABI_ERR_UNSUPPORTED;
}

int juno_abi_get_strip_source(int strip) {
  if (!abi_strip_ok(strip)) return -1;
  return JUNO_ABI_SOURCE_DCO;
}

void juno_abi_set_strip_level(int strip, float level) {
  if (!abi_strip_ok(strip)) return;
  mix_strip_set_mix(&g_mixer.strips[strip], JUNO_PATCH_LEVEL, level);
}

void juno_abi_set_strip_pan(int strip, float pan) {
  if (!abi_strip_ok(strip)) return;
  mix_strip_set_mix(&g_mixer.strips[strip], JUNO_PATCH_PAN, pan);
}

void juno_abi_set_strip_enabled(int strip, int enabled) {
  if (!abi_strip_ok(strip)) return;
  mix_strip_set_mix(&g_mixer.strips[strip], JUNO_PATCH_ENABLED, enabled ? 1.0f : 0.0f);
}

void juno_abi_set_midi_channel(int strip, int channel) {
  if (!abi_strip_ok(strip)) return;
  mix_strip_set_mix(&g_mixer.strips[strip], JUNO_PATCH_MIDI_CHANNEL, (float)channel);
}

int juno_abi_set_patch_field(int strip, int f, float value) {
  if (!abi_strip_ok(strip)) return -1;
  if (f < 0 || f >= JUNO_PATCH_NFIELDS) return -1;
  if (f == JUNO_PATCH_SOUND) {
    if (!MIX_ISFINITE(value) || value < 0.0f ||
        value > (float)JUNO_ABI_SOURCE_STREAM || value != fm_floorf(value)) return -1;
    if ((int)value != JUNO_ABI_SOURCE_DCO) return JUNO_ABI_ERR_UNSUPPORTED;
    return 0;
  }
  if (f == JUNO_PATCH_ROOT_NOTE) {
    if (!MIX_ISFINITE(value) || value < 0.0f || value > 127.0f) return -1;
    g_root[strip] = value;
    return 0;
  }
  mix_strip_set_mix(&g_mixer.strips[strip], f, value);
  return 0;
}

float juno_abi_get_patch_field(int strip, int f) {
  if (!abi_strip_ok(strip) || f < 0 || f >= JUNO_PATCH_NFIELDS) return 0.0f;
  if (f == JUNO_PATCH_SOUND) return (float)JUNO_ABI_SOURCE_DCO;
  if (f == JUNO_PATCH_ROOT_NOTE) return g_root[strip];
  return mix_strip_get_mix(&g_mixer.strips[strip], f);
}

int juno_abi_patch_field_count(void) { return JUNO_PATCH_NFIELDS; }

const char *juno_abi_patch_field_name(int f) {
  if (f < 0 || f >= JUNO_PATCH_NFIELDS) return "";
  return juno_patch_field_name[f];
}

float juno_abi_patch_field_default(int strip, int f) {
  if (f < 0 || f >= JUNO_PATCH_NFIELDS) return 0.0f;
  if (f == JUNO_PATCH_MIDI_CHANNEL) {
    if (strip < 0 || strip >= MIX_MAX_STRIPS) return 1.0f;
    return JUNO_PATCH_DEFAULT_CHANNEL(strip);
  }
  return juno_patch_field_default[f];
}

int juno_abi_program_change(int strip, const float *params, const float *patch) {
  MixStrip *s;
  int i;

  if (!abi_strip_ok(strip)) return -1;
  if (params) {
    for (i = 0; i < JUNO_NPARAMS; i++)
      if (!MIX_ISFINITE(params[i])) return -1;
  }
  if (patch) {
    float sound, root;
    for (i = 0; i < JUNO_PATCH_NFIELDS; i++)
      if (!MIX_ISFINITE(patch[i])) return -1;
    sound = patch[JUNO_PATCH_SOUND];
    if (sound < 0.0f || sound > (float)JUNO_ABI_SOURCE_STREAM || sound != fm_floorf(sound))
      return -1;
    root = patch[JUNO_PATCH_ROOT_NOTE];
    if (root < 0.0f || root > 127.0f) return -1;
  }

  if (params) {
    for (i = 0; i < JUNO_NPARAMS; i++)
      juno_engine_set_param(&g_mixer.strips[strip].engine, i, params[i]);
  }
  s = &g_mixer.strips[strip];
  if (patch) {
    for (i = 0; i < JUNO_PATCH_NFIELDS; i++) {
      if (i == JUNO_PATCH_SOUND || i == JUNO_PATCH_ROOT_NOTE) continue;
      mix_strip_set_mix(s, i, patch[i]);
    }
    g_root[strip] = patch[JUNO_PATCH_ROOT_NOTE];
  }
  return 0;
}

int juno_abi_master_field_count(void) { return JUNO_MASTER_NFIELDS; }

const char *juno_abi_master_field_name(int f) {
  if (f < 0 || f >= JUNO_MASTER_NFIELDS) return "";
  return juno_master_field_name[f];
}

float juno_abi_master_field_default(int f) {
  if (f < 0 || f >= JUNO_MASTER_NFIELDS) return 0.0f;
  return juno_master_field_default[f];
}

int juno_abi_set_master_field(int f, float value) {
  if (!g_ready) return -1;
  if (f < 0 || f >= JUNO_MASTER_NFIELDS) return -1;
  mix_master_set(&g_mixer.master, f, value, g_mixer.sr);
  return 0;
}

float juno_abi_get_master_field(int f) {
  if (!g_ready || f < 0 || f >= JUNO_MASTER_NFIELDS) return 0.0f;
  return mix_master_get(&g_mixer.master, f);
}

void juno_abi_set_master_ceiling(float ceiling) {
  if (!g_ready) return;
  mix_master_set(&g_mixer.master, JUNO_MASTER_CEILING, ceiling, g_mixer.sr);
}

void juno_abi_set_master_out_gain(float gain) {
  if (!g_ready) return;
  mix_master_set(&g_mixer.master, JUNO_MASTER_OUT_GAIN, gain, g_mixer.sr);
}

void juno_abi_set_master_tape(float amount, float tone) {
  if (!g_ready) return;
  mix_master_set_tape(&g_mixer.master, amount, tone);
}

void juno_abi_set_master_drift(float depth, float wow_hz, float flutter_hz) {
  if (!g_ready) return;
  mix_master_set_drift(&g_mixer.master, depth, wow_hz, flutter_hz, g_mixer.sr);
}

void juno_abi_set_compressor(int on, float threshold, float ratio,
                             float attack_s, float release_s, float makeup,
                             float knee_db) {
  if (!g_ready) return;
  g_mixer.master.compOn        = on ? 1 : 0;
  g_mixer.master.compThreshold = threshold;
  g_mixer.master.compRatio     = ratio;
  g_mixer.master.compAttack    = attack_s;
  g_mixer.master.compRelease   = release_s;
  g_mixer.master.compMakeup    = makeup;
  g_mixer.master.compKnee      = knee_db;
  mix_master_set_times(&g_mixer.master, g_mixer.sr);
}

int juno_abi_render(int n) {
  if (!g_ready) return -1;
  if (n < 0 || n > g_maxBlock) return -2;
  return mixer_render(&g_mixer, g_outL, g_outR, n) == JUNO_OK ? 0 : -3;
}

float *juno_abi_out_l(void) { return g_outL; }
float *juno_abi_out_r(void) { return g_outR; }

int juno_abi_param_count(void) { return JUNO_NPARAMS; }

const char *juno_abi_param_name(int param) {
  if (param < 0 || param >= JUNO_NPARAMS) return "";
  return juno_param_name[param];
}

float juno_abi_param_default(int param) {
  if (param < 0 || param >= JUNO_NPARAMS) return 0.0f;
  return juno_param_default[param];
}

int juno_abi_any_active(void) {
  int i;
  if (!g_ready) return 0;
  for (i = 0; i < g_mixer.nstrips; i++)
    if (juno_engine_any_active(&g_mixer.strips[i].engine)) return 1;
  return 0;
}

const JunoEngine *juno_abi_strip_engine(int strip) {
  if (!abi_strip_ok(strip)) return NULL;
  return &g_mixer.strips[strip].engine;
}

void juno_abi_shutdown(void) {
  if (!g_ready) return;
  mixer_free(&g_mixer);
  g_ready = 0;
  g_maxBlock = 0;
}
