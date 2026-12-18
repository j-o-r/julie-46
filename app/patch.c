#include "patch.h"
#include "engine.h"
#include "factory.h"
#include "juno_abi.h"
#include "juno_params.h"
#include "juno_state.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char g_dir[512];
static char g_track_name[APP_SYNTH_TRACKS][PATCH_NAME_LEN];
static char g_slot_name[PATCH_SLOTS][PATCH_NAME_LEN];
static unsigned char g_slot_used[PATCH_SLOTS];
static int g_current[APP_SYNTH_TRACKS];
static unsigned char g_dirty[APP_SYNTH_TRACKS];
static int g_ready;

static void copy_name(char *dst, const char *src) {
  int i = 0;
  if (!src) src = "";
  while (src[i] && i < PATCH_NAME_LEN - 1) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = 0;
}

static int name_ok(const char *name) {
  int n = 0;
  if (!name) return 0;
  while (name[n]) {
    unsigned char c = (unsigned char)name[n];
    if (n >= PATCH_NAME_LEN - 1) return 0;
    if (c < 32 || c > 126) return 0;
    n++;
  }
  return 1;
}

static int mkdir_p(const char *path) {
  char buf[512];
  int i, n;
  if (!path || !path[0]) return -1;
  n = snprintf(buf, sizeof buf, "%s", path);
  if (n < 0 || n >= (int)sizeof buf) return -1;
  for (i = 1; buf[i]; i++) {
    if (buf[i] != '/') continue;
    buf[i] = 0;
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) return -1;
    buf[i] = '/';
  }
  if (mkdir(buf, 0755) != 0 && errno != EEXIST) return -1;
  return 0;
}

static int slot_path(char *out, int cap, int slot, const char *suffix) {
  int n;
  if (!g_ready || slot < 0 || slot >= PATCH_SLOTS) return -1;
  n = snprintf(out, (size_t)cap, "%s/%d.patch%s", g_dir, slot, suffix ? suffix : "");
  if (n < 0 || n >= cap) return -1;
  return 0;
}

static int read_slot(int slot, float *param, float *field, char *name) {
  char path[640];
  char line[160];
  FILE *f;
  int i, np, nf;
  if (slot_path(path, (int)sizeof path, slot, "") != 0) return 0;
  f = fopen(path, "r");
  if (!f) return 0;
  if (!fgets(line, (int)sizeof line, f) ||
      strncmp(line, "julie-166 patch 1", 17) != 0) {
    fclose(f);
    return 0;
  }
  np = juno_abi_param_count();
  if (np > JUNO_NPARAMS) np = JUNO_NPARAMS;
  nf = juno_abi_patch_field_count();
  if (nf > JUNO_PATCH_NFIELDS) nf = JUNO_PATCH_NFIELDS;
  for (i = 0; i < np; i++) param[i] = juno_abi_param_default(i);
  for (i = 0; i < nf; i++) field[i] = juno_abi_patch_field_default(0, i);
  name[0] = 0;
  while (fgets(line, (int)sizeof line, f)) {
    char *p = line;
    char *key;
    int n;
    while (*p == ' ') p++;
    n = (int)strlen(p);
    while (n > 0 && (p[n - 1] == '\n' || p[n - 1] == '\r')) p[--n] = 0;
    if (!*p) continue;
    key = p;
    while (*p && *p != ' ') p++;
    if (*p) *p++ = 0;
    while (*p == ' ') p++;
    if (strcmp(key, "name") == 0) {
      if (strcmp(p, "-") != 0) copy_name(name, p);
      continue;
    }
    if (strcmp(key, "sample") == 0 || strcmp(key, "region") == 0) continue;
    for (i = 0; i < np; i++) {
      const char *pn = juno_abi_param_name(i);
      if (pn && strcmp(pn, key) == 0) {
        param[i] = strtof(p, 0);
        break;
      }
    }
    if (i < np) continue;
    for (i = 0; i < nf; i++) {
      const char *pn = juno_abi_patch_field_name(i);
      if (pn && strcmp(pn, key) == 0) {
        field[i] = strtof(p, 0);
        break;
      }
    }
  }
  fclose(f);
  return 1;
}

int patches_init(const char *dir) {
  int slot, track;
  if (!dir || !dir[0] || mkdir_p(dir) != 0) return -1;
  if (snprintf(g_dir, sizeof g_dir, "%s", dir) >= (int)sizeof g_dir) return -1;
  g_ready = 1;
  for (track = 0; track < APP_SYNTH_TRACKS; track++) {
    g_track_name[track][0] = 0;
    g_current[track] = -1;
    g_dirty[track] = 0;
  }
  for (slot = 0; slot < PATCH_SLOTS; slot++) {
    float param[JUNO_NPARAMS];
    float field[JUNO_PATCH_NFIELDS];
    g_slot_name[slot][0] = 0;
    g_slot_used[slot] = 0;
    if (read_slot(slot, param, field, g_slot_name[slot]))
      g_slot_used[slot] = 1;
    else if (factory_name(slot)) {
      g_slot_used[slot] = 1;
      copy_name(g_slot_name[slot], factory_name(slot));
    }
  }
  return 0;
}

int patch_set_name(int track, const char *name) {
  if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS) return -1;
  if (!name_ok(name)) return -1;
  copy_name(g_track_name[track], name);
  return 0;
}

const char *patch_name(int track) {
  if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS) return "";
  return g_track_name[track];
}

int patch_used(int slot) {
  if (!g_ready || slot < 0 || slot >= PATCH_SLOTS) return 0;
  return g_slot_used[slot] ? 1 : 0;
}

const char *patch_slot_name(int slot) {
  if (!g_ready || slot < 0 || slot >= PATCH_SLOTS) return "free";
  if (!g_slot_used[slot]) return "free";
  if (!g_slot_name[slot][0]) return "-";
  return g_slot_name[slot];
}

int patch_save(int track, int slot) {
  char path[640], tmp[660];
  FILE *f;
  int i, np, nf;
  const char *shown;
  if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS) return -1;
  if (slot_path(path, (int)sizeof path, slot, "") != 0) return -1;
  if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;
  f = fopen(tmp, "w");
  if (!f) return -1;
  shown = g_track_name[track][0] ? g_track_name[track] : "-";
  if (fprintf(f, "julie-166 patch 1\n") < 0 ||
      fprintf(f, "name %s\n", shown) < 0 ||
      fprintf(f, "sample -\n") < 0) {
    fclose(f);
    remove(tmp);
    return -1;
  }
  np = juno_abi_param_count();
  for (i = 0; i < np; i++) {
    const char *pn = juno_abi_param_name(i);
    if (!pn || !pn[0]) continue;
    if (fprintf(f, "%s %.9g\n", pn, (double)juno_abi_get_param(track, i)) < 0) {
      fclose(f);
      remove(tmp);
      return -1;
    }
  }
  nf = juno_abi_patch_field_count();
  for (i = 0; i < nf; i++) {
    const char *pn = juno_abi_patch_field_name(i);
    if (!pn || !pn[0]) continue;
    if (fprintf(f, "%s %.9g\n", pn,
                (double)juno_abi_get_patch_field(track, i)) < 0) {
      fclose(f);
      remove(tmp);
      return -1;
    }
  }
  if (fflush(f) != 0 || fclose(f) != 0) {
    remove(tmp);
    return -1;
  }
  if (rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }
  copy_name(g_slot_name[slot], g_track_name[track]);
  g_slot_used[slot] = 1;
  g_current[track] = slot;
  g_dirty[track] = 0;
  return 0;
}

int patch_current(int track) {
  if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS) return -1;
  return g_current[track];
}

int patch_dirty(int track) {
  if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS) return 0;
  return g_dirty[track] ? 1 : 0;
}

void patch_touch(int track) {
  if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS) return;
  g_dirty[track] = 1;
}

int patch_load(int track, int slot) {
  float param[JUNO_NPARAMS];
  float field[JUNO_PATCH_NFIELDS];
  char name[PATCH_NAME_LEN];
  float channel;
  int i, np, nf, found;
  if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS) return -1;
  if (slot < 0 || slot >= PATCH_SLOTS) return -1;
  np = juno_abi_param_count();
  if (np > JUNO_NPARAMS) np = JUNO_NPARAMS;
  nf = juno_abi_patch_field_count();
  if (nf > JUNO_PATCH_NFIELDS) nf = JUNO_PATCH_NFIELDS;
  for (i = 0; i < np; i++) param[i] = juno_abi_param_default(i);
  for (i = 0; i < nf; i++) field[i] = juno_abi_patch_field_default(track, i);
  name[0] = 0;
  found = read_slot(slot, param, field, name);
  if (!found && factory_name(slot)) {
    factory_params(slot, param);
    copy_name(name, factory_name(slot));
    found = 1;
  }
  channel = juno_abi_get_patch_field(track, JUNO_PATCH_MIDI_CHANNEL);
  field[JUNO_PATCH_MIDI_CHANNEL] = channel;
  if (juno_abi_program_change(track, param, field) != 0) return -1;
  copy_name(g_track_name[track], name);
  if (found) {
    copy_name(g_slot_name[slot], name);
    g_slot_used[slot] = 1;
  }
  g_current[track] = slot;
  g_dirty[track] = 0;
  return 0;
}
