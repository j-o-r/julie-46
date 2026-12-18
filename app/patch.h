#ifndef JULIE46_PATCH_H
#define JULIE46_PATCH_H

/* Slots 0..127, the same files as julie-166: "N.patch", header
 * "julie-166 patch 1". The name is a line in the file. The numbers are
 * the engine's parameter and patch-field names. Loading keeps the
 * track's MIDI channel. A missing file loads the init voice and the
 * slot stays free. */
#define PATCH_SLOTS 128
#define PATCH_NAME_LEN 24

int patches_init(const char *dir);
int patch_set_name(int track, const char *name);
const char *patch_name(int track);
int patch_save(int track, int slot);
int patch_load(int track, int slot);
int patch_used(int slot);
const char *patch_slot_name(int slot);

/* The slot last loaded or saved on this track, or -1. A stored edit
 * sets the dirty mark; load and save clear it. */
int patch_current(int track);
int patch_dirty(int track);
void patch_touch(int track);

#endif
