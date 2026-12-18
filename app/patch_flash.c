/* The 128 patch slots, packed into eight flash objects.
 *
 * A store object holds 3840 bytes. One slot is a name plus the voice, about
 * 236 bytes, so sixteen slots share one object. One hundred and twenty-eight
 * separate objects would not fit the data area. The host still writes the
 * julie-166 text files; this file is the device image and the board simulator.
 */
#include "app.h"
#include "engine.h"
#include "factory.h"
#include "juno_abi.h"
#include "juno_params.h"
#include "juno_state.h"
#include "patch.h"

#define PATCH_PER 16
#define PATCH_BANKS 8
#define PATCH_MAGIC 0x50343601u

typedef struct {
    char name[PATCH_NAME_LEN];
    uint8_t used;
    uint8_t pad[3];
    float param[JUNO_NPARAMS];
    float field[JUNO_PATCH_NFIELDS];
} patch_rec;

typedef struct {
    uint32_t magic;
    patch_rec rec[PATCH_PER];
} patch_bank;

_Static_assert(sizeof(patch_rec) == 24u + 4u + (unsigned)JUNO_NPARAMS * 4u +
                                          (unsigned)JUNO_PATCH_NFIELDS * 4u,
               "a patch record is the name, a flag, and the voice");
_Static_assert(sizeof(patch_bank) <= PLAT_STORE_MAX, "sixteen patches fit one object");
_Static_assert(OBJ_BANK0 + PATCH_BANKS == OBJ_KIT0, "kit objects follow the patch banks");

static int g_ready;
static char g_track[APP_SYNTH_TRACKS][PATCH_NAME_LEN];
static char g_name[PATCH_SLOTS][PATCH_NAME_LEN];
static uint8_t g_used[PATCH_SLOTS];
static int g_current[APP_SYNTH_TRACKS];
static uint8_t g_dirty[APP_SYNTH_TRACKS];
static patch_bank g_bank;

static void copy_name(char *d, const char *s)
{
    int i = 0;
    if (!s)
        s = "";
    while (s[i] && i < PATCH_NAME_LEN - 1) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}

static int name_ok(const char *s)
{
    int n = 0;
    if (!s)
        return 0;
    while (s[n]) {
        unsigned c = (unsigned char)s[n];
        if (c < 32u || c > 126u)
            return 0;
        if (++n >= PATCH_NAME_LEN)
            return 0;
    }
    return 1;
}

static void bank_clear(void)
{
    unsigned i;
    unsigned char *p = (unsigned char *)&g_bank;
    for (i = 0; i < sizeof g_bank; i++)
        p[i] = 0;
    g_bank.magic = PATCH_MAGIC;
}

static int bank_load(int bank)
{
    int n;
    if (bank < 0 || bank >= PATCH_BANKS)
        return 0;
    n = plat_store_load((uint32_t)(OBJ_BANK0 + bank), &g_bank, sizeof g_bank);
    if (n != (int)sizeof g_bank || g_bank.magic != PATCH_MAGIC)
        return 0;
    return 1;
}

static void remember(int slot, const patch_rec *rec)
{
    if (!rec->used || !name_ok(rec->name)) {
        g_used[slot] = 0;
        g_name[slot][0] = 0;
        return;
    }
    g_used[slot] = 1;
    copy_name(g_name[slot], rec->name);
}

int patches_init(const char *dir)
{
    int bank, i;
    (void)dir;
    for (i = 0; i < APP_SYNTH_TRACKS; i++) {
        g_track[i][0] = 0;
        g_current[i] = -1;
        g_dirty[i] = 0;
    }
    for (i = 0; i < PATCH_SLOTS; i++) {
        g_used[i] = 0;
        g_name[i][0] = 0;
    }
    for (bank = 0; bank < PATCH_BANKS; bank++) {
        if (!bank_load(bank))
            continue;
        for (i = 0; i < PATCH_PER; i++)
            remember(bank * PATCH_PER + i, &g_bank.rec[i]);
    }
    for (i = 0; i < FACTORY_PATCHES; i++) {
        if (g_used[i])
            continue;
        g_used[i] = 1;
        copy_name(g_name[i], factory_name(i));
    }
    g_ready = 1;
    return 0;
}

int patch_set_name(int track, const char *name)
{
    if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS)
        return -1;
    if (!name_ok(name))
        return -1;
    copy_name(g_track[track], name);
    return 0;
}

const char *patch_name(int track)
{
    if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS)
        return "";
    return g_track[track];
}

int patch_used(int slot)
{
    if (!g_ready || slot < 0 || slot >= PATCH_SLOTS)
        return 0;
    return g_used[slot] ? 1 : 0;
}

const char *patch_slot_name(int slot)
{
    if (!g_ready || slot < 0 || slot >= PATCH_SLOTS)
        return "free";
    if (!g_used[slot])
        return "free";
    if (!g_name[slot][0])
        return "-";
    return g_name[slot];
}

int patch_current(int track)
{
    if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS)
        return -1;
    return g_current[track];
}

int patch_dirty(int track)
{
    if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS)
        return 0;
    return g_dirty[track] ? 1 : 0;
}

void patch_touch(int track)
{
    if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS)
        return;
    g_dirty[track] = 1;
}

int patch_save(int track, int slot)
{
    int bank, at, i, np, nf;
    if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS)
        return -1;
    if (slot < 0 || slot >= PATCH_SLOTS)
        return -1;
    bank = slot / PATCH_PER;
    at = slot % PATCH_PER;
    if (!bank_load(bank))
        bank_clear();
    copy_name(g_bank.rec[at].name, g_track[track]);
    g_bank.rec[at].used = 1;
    g_bank.rec[at].pad[0] = g_bank.rec[at].pad[1] = g_bank.rec[at].pad[2] = 0;
    np = juno_abi_param_count();
    if (np > JUNO_NPARAMS)
        np = JUNO_NPARAMS;
    for (i = 0; i < np; i++)
        g_bank.rec[at].param[i] = juno_abi_get_param(track, i);
    for (; i < JUNO_NPARAMS; i++)
        g_bank.rec[at].param[i] = juno_abi_param_default(i);
    nf = juno_abi_patch_field_count();
    if (nf > JUNO_PATCH_NFIELDS)
        nf = JUNO_PATCH_NFIELDS;
    for (i = 0; i < nf; i++)
        g_bank.rec[at].field[i] = juno_abi_get_patch_field(track, i);
    for (; i < JUNO_PATCH_NFIELDS; i++)
        g_bank.rec[at].field[i] = juno_abi_patch_field_default(track, i);
    if (plat_store_save((uint32_t)(OBJ_BANK0 + bank), &g_bank, sizeof g_bank) != 0)
        return -1;
    remember(slot, &g_bank.rec[at]);
    g_current[track] = slot;
    g_dirty[track] = 0;
    return 0;
}

int patch_load(int track, int slot)
{
    float param[JUNO_NPARAMS];
    float field[JUNO_PATCH_NFIELDS];
    float channel;
    int bank, at, i, np, nf, stored;
    if (!g_ready || track < 0 || track >= APP_SYNTH_TRACKS)
        return -1;
    if (slot < 0 || slot >= PATCH_SLOTS)
        return -1;
    np = juno_abi_param_count();
    if (np > JUNO_NPARAMS)
        np = JUNO_NPARAMS;
    nf = juno_abi_patch_field_count();
    if (nf > JUNO_PATCH_NFIELDS)
        nf = JUNO_PATCH_NFIELDS;
    for (i = 0; i < np; i++)
        param[i] = juno_abi_param_default(i);
    for (i = 0; i < nf; i++)
        field[i] = juno_abi_patch_field_default(track, i);
    bank = slot / PATCH_PER;
    at = slot % PATCH_PER;
    stored = bank_load(bank) && g_bank.rec[at].used && name_ok(g_bank.rec[at].name);
    if (stored) {
        for (i = 0; i < np; i++)
            param[i] = g_bank.rec[at].param[i];
        for (i = 0; i < nf; i++)
            field[i] = g_bank.rec[at].field[i];
    } else if (factory_name(slot))
        factory_params(slot, param);
    channel = juno_abi_get_patch_field(track, JUNO_PATCH_MIDI_CHANNEL);
    field[JUNO_PATCH_MIDI_CHANNEL] = channel;
    if (juno_abi_program_change(track, param, field) != 0)
        return -1;
    if (stored) {
        copy_name(g_track[track], g_bank.rec[at].name);
        remember(slot, &g_bank.rec[at]);
    } else if (factory_name(slot)) {
        copy_name(g_track[track], factory_name(slot));
        copy_name(g_name[slot], factory_name(slot));
        g_used[slot] = 1;
    } else {
        g_track[track][0] = 0;
    }
    g_current[track] = slot;
    g_dirty[track] = 0;
    return 0;
}
