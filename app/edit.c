#include "edit.h"

#include "ble.h"
#include "engine.h"
#include "juno_abi.h"
#include "juno_fx.h"
#include "juno_params.h"
#include "juno_state.h"
#include "strip.h"

typedef struct {
  int src;
  int index;
  const char *name;
} edit_item;

typedef struct {
  const char *group;
  int n;
  edit_item item[EDIT_SLOTS];
} edit_page;

#define P EDIT_PARAM
#define F EDIT_PATCH

static const edit_page PAGES[] = {
  { "TRACK", 3, {
      { F, JUNO_PATCH_ENABLED, "Enable" },
      { F, JUNO_PATCH_MIDI_CHANNEL, "Channel" },
      { F, JUNO_PATCH_LEVEL, "Level" },
  } },
  { "DCO", 4, {
      { P, JUNO_SAW, "Saw" },
      { P, JUNO_PULSE, "Pulse" },
      { P, JUNO_SUB, "Sub" },
      { P, JUNO_SINE, "Sine" },
  } },
  { "DCO", 3, {
      { P, JUNO_NOISE, "Noise" },
      { P, JUNO_PW, "PW" },
      { P, JUNO_PWM, "PWM" },
  } },
  { "ENV", 4, {
      { P, JUNO_ATTACK, "Attack" },
      { P, JUNO_DECAY, "Decay" },
      { P, JUNO_SUSTAIN, "Sustain" },
      { P, JUNO_RELEASE, "Release" },
  } },
  { "ENV", 3, {
      { P, JUNO_PITCH_ENV, "Pitch Env" },
      { P, JUNO_PITCH_ENV_DECAY, "P Decay" },
      { P, JUNO_VEL_TO_ENV, "Vel Env" },
  } },
  { "VCF", 4, {
      { P, JUNO_HPF, "HPF" },
      { P, JUNO_CUTOFF, "Cutoff" },
      { P, JUNO_RES, "Reso" },
      { P, JUNO_VCF_ENV, "Env Amt" },
  } },
  { "VCF", 3, {
      { P, JUNO_VCF_KEY, "Key" },
      { P, JUNO_DRIVE, "Drive" },
      { P, JUNO_VEL_TO_CUTOFF, "Vel Cut" },
  } },
  { "LFO", 4, {
      { P, JUNO_LFO_RATE, "Rate" },
      { P, JUNO_LFO_DELAY, "Delay" },
      { P, JUNO_LFO_TO_PITCH, "to Pitch" },
      { P, JUNO_LFO_TO_VCF, "to VCF" },
  } },
  { "MW", 4, {
      { P, JUNO_MW_PITCH, "Pitch" },
      { P, JUNO_MW_VCF, "Cutoff" },
      { P, JUNO_MW_PWM, "PWM" },
      { P, JUNO_MW_VCA, "Tremolo" },
  } },
  { "FX", 2, {
      { P, JUNO_CHORUS, "Chorus" },
      { P, JUNO_REVERB, "Rev Send" },
  } },
  { "DELAY", 4, {
      { P, JUNO_DELAY, "Delay" },
      { P, JUNO_DELAY_TIME, "Time" },
      { P, JUNO_DELAY_FB, "Feedback" },
      { P, JUNO_DELAY_TONE, "Tone" },
  } },
  { "PERF", 4, {
      { P, JUNO_GLIDE, "Glide" },
      { P, JUNO_POLYPHONY, "Poly" },
      { P, JUNO_UNISON, "Unison" },
      { P, JUNO_UNISON_DETUNE, "Detune" },
  } },
  { "PERF", 4, {
      { P, JUNO_VEL_AMOUNT, "Velocity" },
      { P, JUNO_VOLUME, "Volume" },
      { F, JUNO_PATCH_PAN, "Pan" },
      { F, JUNO_PATCH_LEVEL, "Level" },
  } },
};

#undef P
#undef F

static int page_ok(int page) {
  return page >= 0 && page < (int)(sizeof PAGES / sizeof PAGES[0]);
}

int edit_pages(void) { return (int)(sizeof PAGES / sizeof PAGES[0]); }

const char *edit_group_name(int page) {
  if (!page_ok(page)) return "";
  return PAGES[page].group;
}

int edit_slot(int page, int slot, int *src, int *index, const char **name) {
  if (!page_ok(page) || slot < 0 || slot >= PAGES[page].n) return 0;
  if (src) *src = PAGES[page].item[slot].src;
  if (index) *index = PAGES[page].item[slot].index;
  if (name) *name = PAGES[page].item[slot].name;
  return 1;
}

/* The julie-166 master bus, four controls to a page. */
static const edit_page BUS[] = {
  /*  Two controls, not four. The tape stage and its Tone are the machine's
   *  character, drawn per boot and not offered to the player: a knob here is an
   *  invitation to set it to 50 and break the instrument. The fields stay in
   *  juno_state.h because they are the storage and the recall path.          */
  { "MASTER", 2, {
      { EDIT_MASTER, JUNO_MASTER_CEILING, "Ceiling" },
      { EDIT_MASTER, JUNO_MASTER_OUT_GAIN, "Trim" },
  } },
  { "MASTER", 4, {
      { EDIT_MASTER, JUNO_MASTER_COMP_ON, "Comp" },
      { EDIT_MASTER, JUNO_MASTER_COMP_THRESHOLD, "Thresh" },
      { EDIT_MASTER, JUNO_MASTER_COMP_RATIO, "Ratio" },
      { EDIT_MASTER, JUNO_MASTER_COMP_ATTACK, "Attack" },
  } },
  { "MASTER", 3, {
      { EDIT_MASTER, JUNO_MASTER_COMP_RELEASE, "Release" },
      { EDIT_MASTER, JUNO_MASTER_COMP_MAKEUP, "Makeup" },
      { EDIT_MASTER, JUNO_MASTER_COMP_KNEE, "Knee" },
  } },
  { "REVERB", 4, {
      { EDIT_MASTER, JUNO_MASTER_REV_DECAY, "Decay" },
      { EDIT_MASTER, JUNO_MASTER_REV_DAMP, "Damp" },
      { EDIT_MASTER, JUNO_MASTER_REV_LOW_CUT, "Low Cut" },
      { EDIT_MASTER, JUNO_MASTER_REV_RETURN, "Return" },
  } },
  /*  Bluetooth MIDI: its own page, last on the bus. The values are words
   *  (ble_page_text), not a float: K2 walks the scan's list and K3 connects. */
  { "BLE", 4, {
      { EDIT_BLE, BLE_K_SWITCH, "Bluetooth" },
      { EDIT_BLE, BLE_K_DEVICE, "Device" },
      { EDIT_BLE, BLE_K_LINK, "Link" },
      { EDIT_BLE, BLE_K_STATUS, "Status" },
  } },
};

static int bus_ok(int page) {
  return page >= 0 && page < (int)(sizeof BUS / sizeof BUS[0]);
}

int edit_bus_pages(void) { return (int)(sizeof BUS / sizeof BUS[0]); }

int edit_bus_ble_page(void) {
  int i;
  for (i = 0; i < (int)(sizeof BUS / sizeof BUS[0]); i++)
    if (BUS[i].n > 0 && BUS[i].item[0].src == EDIT_BLE) return i;
  return -1;
}

int edit_bus_is_ble(int page) {
  return bus_ok(page) && BUS[page].n > 0 && BUS[page].item[0].src == EDIT_BLE;
}

const char *edit_bus_group(int page) {
  if (!bus_ok(page)) return "";
  return BUS[page].group;
}

int edit_bus_slot(int page, int slot, int *src, int *index, const char **name) {
  if (!bus_ok(page) || slot < 0 || slot >= BUS[page].n) return 0;
  if (src) *src = BUS[page].item[slot].src;
  if (index) *index = BUS[page].item[slot].index;
  if (name) *name = BUS[page].item[slot].name;
  return 1;
}

/* CC for a voice parameter, or -1. options is 0 for 0..1 and the
 * option count when the stored value is an index. Pan is CC 89. */
static int param_cc(int param, int *options) {
  if (options) *options = 0;
  switch (param) {
    case JUNO_LFO_RATE: return 76;
    case JUNO_LFO_DELAY: return 77;
    case JUNO_LFO_TO_VCF: return 78;
    case JUNO_SAW: return 80;
    case JUNO_PULSE: return 81;
    case JUNO_SUB: return 82;
    case JUNO_NOISE: return 83;
    case JUNO_SINE: return 98;
    case JUNO_PW: return 90;
    case JUNO_PWM: return 79;
    case JUNO_HPF: return 84;
    case JUNO_CUTOFF: return 74;
    case JUNO_RES: return 71;
    case JUNO_VCF_ENV: return 73;
    case JUNO_VCF_KEY: return 88;
    case JUNO_ATTACK: return 85;
    case JUNO_DECAY: return 75;
    case JUNO_SUSTAIN: return 87;
    case JUNO_RELEASE: return 86;
    case JUNO_GLIDE: return 5;
    case JUNO_VOLUME: return 7;
    case JUNO_CHORUS:
      if (options) *options = 4;
      return 91;
    case JUNO_DELAY: return 94;
    case JUNO_DELAY_TIME: return 95;
    case JUNO_DELAY_FB: return 96;
    case JUNO_DELAY_TONE: return 97;
    case JUNO_REVERB: return 92;
    case JUNO_DRIVE: return 72;
    default: return -1;
  }
}

int edit_cc(int src, int index) {
  if (src == EDIT_PATCH && index == JUNO_PATCH_PAN) return 89;
  if (src == EDIT_PARAM) return param_cc(index, 0);
  return -1;
}

static int track_ok(int track) {
  return track >= 0 && track < APP_SYNTH_TRACKS;
}

static void range_of(int src, int index, float *lo, float *hi, int *quant) {
  *quant = 0;
  *lo = 0.0f;
  *hi = 1.0f;
  if (src == EDIT_PATCH && index == JUNO_PATCH_PAN) {
    *lo = -1.0f;
    *hi = 1.0f;
    return;
  }
  if (src == EDIT_PATCH && index == JUNO_PATCH_MIDI_CHANNEL) {
    *lo = 1.0f;
    *hi = 16.0f;
    *quant = 1;
    return;
  }
  if (src == EDIT_PATCH && index == JUNO_PATCH_ENABLED) {
    *hi = 1.0f;
    *quant = 1;
    return;
  }
  if (src == EDIT_MASTER) {
    switch (index) {
      case JUNO_MASTER_CEILING: *lo = 0.01f; return;
      case JUNO_MASTER_OUT_GAIN: *hi = 4.0f; return;
      case JUNO_MASTER_COMP_ON: *quant = 1; return;
      case JUNO_MASTER_COMP_RATIO: *lo = 1.0f; *hi = 20.0f; return;
      case JUNO_MASTER_COMP_ATTACK: *hi = 0.2f; return;
      case JUNO_MASTER_COMP_RELEASE: *hi = 1.0f; return;
      case JUNO_MASTER_COMP_MAKEUP: *hi = 4.0f; return;
      case JUNO_MASTER_COMP_KNEE: *hi = 12.0f; return;
      default: return;
    }
  }
  if (src != EDIT_PARAM) return;
  if (index == JUNO_CHORUS) { *hi = 3.0f; *quant = 1; }
  else if (index == JUNO_UNISON) { *hi = 5.0f; *quant = 1; }
}

static float read_value(int track, int src, int index) {
  if (src == EDIT_MASTER) return juno_abi_get_master_field(index);
  if (src == EDIT_BLE) return 0.0f;   /* (words: ble_page_text; ble_page_nudge acts at once) */
  if (!track_ok(track)) return 0.0f;
  if (src == EDIT_PATCH && index == JUNO_PATCH_ENABLED)
    return strip_enabled(track) ? 1.0f : 0.0f;
  if (src == EDIT_PATCH && index == JUNO_PATCH_MIDI_CHANNEL)
    return (float)strip_channel(track);
  if (src == EDIT_PATCH) return juno_abi_get_patch_field(track, index);
  if (src == EDIT_PARAM) return juno_abi_get_param(track, index);
  return 0.0f;
}

static void write_value(int track, int src, int index, float value) {
  if (src == EDIT_MASTER) {
    juno_abi_set_master_field(index, value);
    return;
  }
  if (src == EDIT_BLE) return;        /* (ble_page_nudge) */
  if (!track_ok(track)) return;
  if (src == EDIT_PATCH && index == JUNO_PATCH_ENABLED) {
    strip_set_enabled(track, value >= 0.5f);
    return;
  }
  if (src == EDIT_PATCH && index == JUNO_PATCH_MIDI_CHANNEL) {
    int ch = (int)(value + 0.5f);
    strip_set_channel(track, ch);
    return;
  }
  if (src == EDIT_PATCH) juno_abi_set_patch_field(track, index, value);
  else if (src == EDIT_PARAM) juno_abi_set_param(track, index, value);
}

float edit_value(int track, int page, int slot) {
  int src, index;
  if (!edit_slot(page, slot, &src, &index, 0)) return 0.0f;
  return read_value(track, src, index);
}

float edit_bus_value(int page, int slot) {
  int src, index;
  if (!edit_bus_slot(page, slot, &src, &index, 0)) return 0.0f;
  return read_value(0, src, index);
}

static void copy_text(char *out, int cap, const char *s) {
  int i = 0;
  if (!out || cap < 1) return;
  if (!s) s = "";
  while (s[i] && i < cap - 1) {
    out[i] = s[i];
    i++;
  }
  out[i] = 0;
}

static void int_text(int v, char *out, int cap) {
  char t[8];
  int n = 0;
  int i = 0;
  unsigned u;
  if (!out || cap < 1) return;
  if (v < 0) {
    out[i++] = '-';
    v = -v;
  }
  u = (unsigned)v;
  do {
    t[n++] = (char)('0' + (u % 10u));
    u /= 10u;
  } while (u && n < 7);
  while (n && i < cap - 1) out[i++] = t[--n];
  out[i] = 0;
}

void edit_format(int src, int index, float value, char *out, int cap) {
  int q;
  if (!out || cap < 1) return;
  out[0] = 0;
  if (src == EDIT_BLE) {
    ble_page_text(index, out, cap);
    return;
  }
  if (src == EDIT_PATCH && index == JUNO_PATCH_ENABLED) {
    copy_text(out, cap, value >= 0.5f ? "on" : "off");
    return;
  }
  if (src == EDIT_PATCH && index == JUNO_PATCH_MIDI_CHANNEL) {
    int_text((int)(value + 0.5f), out, cap);
    return;
  }
  if (src == EDIT_PATCH && index == JUNO_PATCH_PAN) {
    int side = (int)(value * 100.0f + (value < 0.0f ? -0.5f : 0.5f));
    if (side < -2) {
      copy_text(out, cap, "L ");
      int_text(-side, out + 2, cap - 2);
    } else if (side > 2) {
      copy_text(out, cap, "R ");
      int_text(side, out + 2, cap - 2);
    } else {
      copy_text(out, cap, "C");
    }
    return;
  }
  if (src == EDIT_PARAM && index == JUNO_CHORUS) {
    static const char *const mode[] = { "Off", "I", "II", "I+II" };
    q = (int)(value + 0.5f);
    copy_text(out, cap, (q >= 0 && q <= 3) ? mode[q] : "?");
    return;
  }
  if (src == EDIT_PARAM && index == JUNO_POLYPHONY) {
    int_text(juno_polyphony_notes(value), out, cap);
    return;
  }
  if (src == EDIT_PARAM && index == JUNO_UNISON) {
    q = (int)(value + 0.5f);
    if (q <= 0) copy_text(out, cap, "Off");
    else {
      if (q > 5) q = 5;
      int_text(q + 1, out, cap);
    }
    return;
  }
  if (src == EDIT_MASTER) {
    if (index == JUNO_MASTER_REV_DECAY) {
      int cs = (int)(100.0f * juno_reverb_seconds(value) + 0.5f);
      char label[] = "0.00 s";
      label[0] = (char)('0' + cs / 100);
      label[2] = (char)('0' + cs / 10 % 10);
      label[3] = (char)('0' + cs % 10);
      copy_text(out, cap, label);
      return;
    }
    if (index == JUNO_MASTER_REV_LOW_CUT) {
      int n = 0;
      int_text((int)(juno_reverb_low_cut_hz(value) + 0.5f), out, cap);
      while (out[n]) ++n;
      copy_text(out + n, cap - n, " Hz");
      return;
    }
    if (index == JUNO_MASTER_COMP_ON) {
      copy_text(out, cap, value >= 0.5f ? "on" : "off");
      return;
    }
    if (index == JUNO_MASTER_OUT_GAIN || index == JUNO_MASTER_COMP_MAKEUP) {
      int t = (int)(value * 10.0f + 0.5f);
      int whole, frac, n = 0;
      char tmp[8];
      if (t < 0) t = 0;
      whole = t / 10;
      frac = t % 10;
      int_text(whole, tmp, (int)sizeof tmp);
      while (tmp[n] && n < cap - 1) {
        out[n] = tmp[n];
        n++;
      }
      if (n < cap - 1) out[n++] = '.';
      if (n < cap - 1) out[n++] = (char)('0' + frac);
      out[n] = 0;
      return;
    }
    if (index == JUNO_MASTER_COMP_RATIO) {
      int t = (int)(value * 10.0f + 0.5f);
      int whole, frac, n;
      if (t < 10) t = 10;
      whole = t / 10;
      frac = t % 10;
      int_text(whole, out, cap);
      n = 0;
      while (out[n]) n++;
      if (frac && n < cap - 1) {
        out[n++] = '.';
        if (n < cap - 1) out[n++] = (char)('0' + frac);
      }
      if (n < cap - 1) out[n++] = ':';
      if (n < cap - 1) out[n++] = '1';
      out[n] = 0;
      return;
    }
    if (index == JUNO_MASTER_COMP_ATTACK || index == JUNO_MASTER_COMP_RELEASE) {
      int ms = (int)(value * 1000.0f + 0.5f);
      int n = 0;
      if (ms < 0) ms = 0;
      int_text(ms, out, cap);
      while (out[n]) n++;
      if (n < cap - 1) out[n++] = ' ';
      if (n < cap - 1) out[n++] = 'm';
      if (n < cap - 1) out[n++] = 's';
      out[n] = 0;
      return;
    }
    if (index == JUNO_MASTER_COMP_KNEE) {
      int db = (int)(value + 0.5f);
      int n = 0;
      if (db < 0) db = 0;
      int_text(db, out, cap);
      while (out[n]) n++;
      if (n < cap - 1) out[n++] = ' ';
      if (n < cap - 1) out[n++] = 'd';
      if (n < cap - 1) out[n++] = 'B';
      out[n] = 0;
      return;
    }
  }
  if (src == EDIT_PARAM && index == JUNO_DELAY_TIME) {
    /* Tenths of a millisecond distinguish adjacent CC steps at 30 ms. */
    int tenths = (int)(10000.0f * juno_delay_seconds(value, APP_DELAY_MAX_S) + 0.5f);
    char suffix[] = ".0 ms";
    int n = 0;
    int_text(tenths / 10, out, cap);
    while (out[n]) ++n;
    suffix[1] = (char)('0' + tenths % 10);
    copy_text(out + n, cap - n, suffix);
    return;
  }
  q = (int)(value * 100.0f + 0.5f);
  if (q < 0) q = 0;
  if (q > 100) q = 100;
  int_text(q, out, cap);
}

static void nudge_at(int track, int src, int index, int detents) {
  int quant;
  float lo, hi, v, step;
  if (!detents) return;
  range_of(src, index, &lo, &hi, &quant);
  v = read_value(track, src, index);
  step = quant ? 1.0f : (hi - lo) / 64.0f;
  v += (float)detents * step;
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  if (quant) v = (float)(int)(v + (v >= 0.0f ? 0.5f : -0.5f));
  write_value(track, src, index, v);
}

void edit_nudge(int track, int page, int slot, int detents) {
  int src, index;
  if (!edit_slot(page, slot, &src, &index, 0)) return;
  nudge_at(track, src, index, detents);
}

void edit_bus_nudge(int page, int slot, int detents) {
  int src, index;
  if (!edit_bus_slot(page, slot, &src, &index, 0)) return;
  if (src == EDIT_BLE) {
    ble_page_nudge(index, detents);
    return;
  }
  nudge_at(0, src, index, detents);
}

int edit_apply_cc(int track, int cc, int value) {
  int param, options, i;
  float next;
  if (!track_ok(track) || cc < 0 || cc > 127) return 0;
  if (value < 0) value = 0;
  if (value > 127) value = 127;
  if (cc == 1) {
    juno_abi_set_mod_wheel(track, (float)value / 127.0f);
    return 1;
  }
  if (cc == 89) {
    juno_abi_set_patch_field(track, JUNO_PATCH_PAN,
                             -1.0f + ((float)value / 127.0f) * 2.0f);
    return 1;
  }
  param = -1;
  options = 0;
  for (i = 0; i < JUNO_NPARAMS; i++) {
    int opt = 0;
    int mapped = param_cc(i, &opt);
    if (mapped != cc) continue;
    param = i;
    options = opt;
    break;
  }
  if (param < 0) return 0;
  if (options > 1) {
    int choice = value * options / 128;
    if (choice < 0) choice = 0;
    if (choice >= options) choice = options - 1;
    next = (float)choice;
  } else {
    next = (float)value / 127.0f;
  }
  juno_abi_set_param(track, param, next);
  return 1;
}
