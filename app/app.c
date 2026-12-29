/* Two DCO tracks. The sample loop is the o2 units. */
#include "audio_output.h"
#include "ble.h"
#include "edit.h"
#include "instrument.h"
#include "juno_abi.h"
#include "juno_state.h"
#include "midi_router.h"
#include "patch.h"
#include "strip.h"
#include "mixer.h"   /* MIX_WOW_HZ / MIX_FLUTTER_HZ: the servo rates */
#include "plat.h"
#include "probe.h"
#include "probe.c"
#if FM1B_BLE
#include "btdev.h"    /* the scan's list and its events (lib/btdev, with APP_BTDEV) */
#endif
/*  The BLE page's words and its on/off setting. Included here, not an o2 unit:
 *  its platform calls need the unity build's flags (FM1B_BLE, FM1B_BLE_CENTRAL),
 *  which the host simulator's o2 units do not get. The host tests compile it on
 *  its own (justfile app list), where those flags are 0: the no-radio path. */
#include "ble.c"

#define MASTER_MAGIC 0x4A34364Du /* the stored master bus */

static int ready;
static int focus;
static int editing;
static int global;
static int saving;
static int picking;
static int pick_slot;
static int save_slot;
static int save_at;
static char save_name[PATCH_NAME_LEN];
static int page;
static int octave; /* -2 .. +2, the keyboard */
static int8_t held_note[NKEYS];
static int master_dirty;
static uint32_t master_due;

typedef struct {
    uint32_t magic;
    /* Keep the existing fields, octave and slots at their original offsets. */
    float field[JUNO_MASTER_REV_DECAY];
    int8_t octave;
    uint8_t pad[3];
    int8_t slot[4]; /* two tracks; a longer record's extra slots are ignored */
    float room[JUNO_MASTER_NFIELDS - JUNO_MASTER_REV_DECAY];
} master_rec;
_Static_assert(sizeof(master_rec) == 4u + (unsigned)JUNO_MASTER_NFIELDS * 4u + 8u,
               "settings keep the master, the octave, and the track slots");
static int8_t slot_saved[APP_SYNTH_TRACKS];
static uint32_t keys_held, btn_held;
static char msg_a[16], msg_b[16];
static uint32_t msg_until;
static uint8_t redraw = 1;

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)
{
    char t[8];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 7);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    for (i = 0; i < 15u && a && a[i]; i++)
        msg_a[i] = a[i];
    msg_a[i] = 0;
    for (i = 0; i < 15u && b && b[i]; i++)
        msg_b[i] = b[i];
    msg_b[i] = 0;
    msg_until = plat_ms() + 900u;
    redraw = 1;
}

static int master_sane(int i, float v)
{
    if (v != v)
        return 0;
    switch (i) {
    case JUNO_MASTER_CEILING: return v >= 0.01f && v <= 1.0f;
    case JUNO_MASTER_OUT_GAIN: return v > 0.0f && v <= 4.0f;
    case JUNO_MASTER_TAPE_AMOUNT:
    case JUNO_MASTER_TAPE_TONE:
    case JUNO_MASTER_REV_DECAY:
    case JUNO_MASTER_REV_DAMP:
    case JUNO_MASTER_REV_LOW_CUT:
    case JUNO_MASTER_REV_RETURN:
    case JUNO_MASTER_COMP_THRESHOLD: return v >= 0.0f && v <= 1.0f;
    case JUNO_MASTER_COMP_ON: return v == 0.0f || v == 1.0f;
    case JUNO_MASTER_COMP_RATIO: return v >= 1.0f && v <= 20.0f;
    case JUNO_MASTER_COMP_ATTACK: return v >= 0.0f && v <= 0.2f;
    case JUNO_MASTER_COMP_RELEASE: return v >= 0.0f && v <= 1.0f;
    case JUNO_MASTER_COMP_MAKEUP: return v >= 0.0f && v <= 4.0f;
    case JUNO_MASTER_COMP_KNEE: return v >= 0.0f && v <= 12.0f;
    default: return 0;
    }
}

static void slots_note(void)
{
    int i;
    for (i = 0; i < APP_SYNTH_TRACKS; i++)
        slot_saved[i] = (int8_t)patch_current(i);
}

static int slots_differ(void)
{
    int i;
    for (i = 0; i < APP_SYNTH_TRACKS; i++)
        if (patch_current(i) != (int)slot_saved[i])
            return 1;
    return 0;
}

/*  --- the secret sauce ------------------------------------------------------
 *
 *  ONE draw per boot. The device does not sound the same twice, which is the
 *  point: an analogue machine is different every time you switch it on, and a
 *  digital box is identical forever. Three values come out of one hash:
 *
 *    tape amount  0.10..0.15   ~-1 dB, third harmonic -32..-30 dB (measured)
 *    tape tone    0.35..0.65   the most character per unit risk, because it
 *                              moves the BASS/TOP BALANCE rather than a level
 *    drift depth  0.001..0.002 1.7..3.5 cents of wow and flutter
 *
 *  All three were chosen off the stage's own measurements, not by taste:
 *  amount 0.30 is already an audible effect, and the makeup table is flat
 *  between 0.10 and 0.15, so the character moves while the loudness does not.
 *
 *  WHY THE BOOT SALT IS IN THE RECORD
 *
 *  "Fresh each boot" needs something that survives a power cycle, and this
 *  board offers no entropy at init: plat_chip_uid() is explicitly stable across
 *  updates and wipes, plat_ms() is ~0, and reading uninitialised RAM or a
 *  floating ADC pin is how a feature works most of the time. So the previous
 *  boot's count is kept in master_rec.pad -- three bytes that were already
 *  there and already zero, so the record's SIZE and every existing field's
 *  OFFSET are unchanged and an old record loads byte-identically.
 *
 *  The count is incremented in app_init and written back by master_save(). If
 *  the device is switched off before that save lands, the next boot draws the
 *  same character: the failure mode is "sounds the same once", which is the
 *  mild direction. A power cut can never produce an out-of-range value.
 *
 *  NOT persisted, deliberately: the amount, tone and depth themselves. Storing
 *  them would let a future change to this derivation leave a device stuck with
 *  an old draw, and would make the settings record a second source of truth for
 *  a value nobody can set. They are derived, not configured.
 */
static uint8_t boot_salt_before;   /* pad bytes as loaded: the previous boot */
static uint8_t boot_salt_now;      /* pad bytes to write: this boot         */

/*  Copy exactly n bytes. NOT memcpy: in the device's unity build this file is
 *  one TU with bsp/chip/libc.c, whose memcpy takes a 32-bit length, and
 *  libc/string.h declares a 64-bit one -- including it is three
 *  conflicting-types errors. This file already copies bytes by hand (text_cat),
 *  so it needs no libc here at all.                                          */
static void bytes_copy(void *dst, const void *src, unsigned n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--)
        *d++ = *s++;
}

/*  xorshift32 twice, so a salt that changes by one still moves every output.
 *  The same generator the engine uses for its noise (juno.h), for the same
 *  reason: deterministic, cheap, no libm, safe on any thread.            */
static uint32_t sauce_next(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x ? x : 0x2545F491u;
    return *s;
}

/*  A value in [lo, hi] from the stream. */
static float sauce_range(uint32_t *s, float lo, float hi) {
    return lo + (hi - lo) * ((float)(sauce_next(s) >> 8) / 16777216.0f);
}

static void sauce_apply(void) {
    uint32_t seed;
    float amount, tone, depth;

    /*  The salt first, so a device with no chip ID still gets a fresh draw. */
    seed = 2166136261u ^ (uint32_t)boot_salt_before * 16777619u;
    seed = sauce_next(&seed);

    /*  The chip ID is mixed in so that two devices from the same batch, booted
     *  the same number of times, do not sound identical. It is NOT the source
     *  of the variation -- it never changes -- it is a fingerprint. A part with
     *  no ID (plat_uid_hash16 returns -1) contributes nothing.            */
    {
        int id = plat_dev_id();
        if (id >= 0)
            seed ^= (uint32_t)id * 2654435761u;
        seed = sauce_next(&seed);
    }

    amount = sauce_range(&seed, 0.10f, 0.15f);
    tone   = sauce_range(&seed, 0.35f, 0.65f);
    depth  = sauce_range(&seed, 0.0010f, 0.0020f);

    /*  The two servo rates wander a little too: a machine whose wow is at the
     *  same rate as the model's would be a preset. +-8% keeps them far from
     *  each other and far from musical tempos.                            */
    juno_abi_set_master_tape(amount, tone);
    juno_abi_set_master_drift(depth,
                              MIX_WOW_HZ * sauce_range(&seed, 0.92f, 1.08f),
                              MIX_FLUTTER_HZ * sauce_range(&seed, 0.92f, 1.08f));

    /*  This boot's count, for master_save to write back. Wraps at 256, which is
     *  a fresh character every switch-on for years even if it cycles.     */
    boot_salt_now = (uint8_t)(boot_salt_before + 1u);
}

static void master_load(void)
{
    master_rec rec;
    int i, n, base = 4 + (int)sizeof rec.field;
    for (i = 0; i < (int)sizeof rec; i++)
        ((uint8_t *)&rec)[i] = 0;
    for (i = 0; i < APP_SYNTH_TRACKS; i++)
        slot_saved[i] = -1;
    n = plat_store_load(OBJ_SETTINGS, &rec, sizeof rec);
    if (n < base || rec.magic != MASTER_MAGIC)
        return;
    /*  The previous boot's count. Read before any early return below, so a
     *  device with a stale record still advances instead of repeating.   */
    bytes_copy(&boot_salt_before, rec.pad, (unsigned)sizeof rec.pad);
    for (i = 0; i < JUNO_MASTER_REV_DECAY; i++)
        if (!master_sane(i, rec.field[i]))
            return;
    /* The previous image stored trim 2.4, and that gain is what flattened a
     * chord. A record that still has exactly that default takes the new one.
     * Any other trim is the player's. */
    if (rec.field[JUNO_MASTER_OUT_GAIN] == 2.4f)
        rec.field[JUNO_MASTER_OUT_GAIN] = juno_abi_master_field_default(JUNO_MASTER_OUT_GAIN);
    for (i = 0; i < JUNO_MASTER_REV_DECAY; i++)
        juno_abi_set_master_field(i, rec.field[i]);
    /* Short records have no room controls. Leave their defaults in place. */
    if (n == (int)sizeof rec) {
        for (i = JUNO_MASTER_REV_DECAY; i < JUNO_MASTER_NFIELDS; i++) {
            float v = rec.room[i - JUNO_MASTER_REV_DECAY];
            if (master_sane(i, v))
                juno_abi_set_master_field(i, v);
        }
    }
    /* An older record has the octave and not the slots. A four-track
     * record carries two extra slots and a kit byte; both are ignored. */
    if (n >= base + 4 && rec.octave >= -2 && rec.octave <= 2)
        octave = rec.octave;
    if (n >= base + 8) {
        for (i = 0; i < APP_SYNTH_TRACKS; i++) {
            int s = rec.slot[i];
            if (s < 0 || s >= PATCH_SLOTS)
                continue;
            if (patch_load(i, s) == 0)
                slot_saved[i] = (int8_t)s;
        }
    }
}

static void master_save(void)
{
    master_rec rec;
    int i;
    uint32_t t0 = plat_ticks24();
    if (!ready)
        return;
    rec.magic = MASTER_MAGIC;
    for (i = 0; i < JUNO_MASTER_REV_DECAY; i++)
        rec.field[i] = juno_abi_get_master_field(i);
    for (i = JUNO_MASTER_REV_DECAY; i < JUNO_MASTER_NFIELDS; i++)
        rec.room[i - JUNO_MASTER_REV_DECAY] = juno_abi_get_master_field(i);
    rec.octave = (int8_t)octave;
    bytes_copy(rec.pad, &boot_salt_now, (unsigned)sizeof rec.pad);
    for (i = 0; i < 4; i++)
        rec.slot[i] = -1;
    for (i = 0; i < APP_SYNTH_TRACKS; i++) {
        int s = patch_current(i);
        rec.slot[i] = (s < 0 || s >= PATCH_SLOTS) ? (int8_t)-1 : (int8_t)s;
    }
    if (plat_store_save(OBJ_SETTINGS, &rec, sizeof rec) == 0) {
        master_dirty = 0;
        slots_note();
    }
    probe_save((plat_ticks24() - t0) / PLAT_TICKS_PER_US);
}

static void master_touch(void)
{
    master_dirty = 1;
    master_due = plat_ms() + 300u;
}

void app_init(void)
{
    focus = 0;
    editing = 0;
    global = 0;
    saving = 0;
    picking = 0;
    pick_slot = 0;
    save_slot = 0;
    save_at = 0;
    save_name[0] = 0;
    msg_a[0] = 0;
    msg_b[0] = 0;
    msg_until = 0;
    page = 0;
    octave = 0;
    for (focus = 0; focus < (int)NKEYS; focus++)
        held_note[focus] = -1;
    focus = 0;
    master_dirty = 0;
    ready = instrument_init() == 0;
    for (focus = 0; focus < APP_SYNTH_TRACKS; focus++)
        slot_saved[focus] = -1;
    focus = 0;
    ble_page_init();
    probe_boot();
    if (ready) {
        patches_init("");
        master_load();
        /*  After the load, so the draw is never overwritten by a recall, and
         *  before the first note, so the instrument has its character from the
         *  first sample it makes.                                          */
        sauce_apply();
        /* Nothing recalled: track 1 starts on the first factory patch. */
        if (patch_current(0) < 0 && patch_used(0))
            patch_load(0, 0);
    }
    redraw = 1;
}

void app_panic(void)
{
    if (ready)
        instrument_panic();
}

static uint32_t midi_in(void)
{
    uint32_t pkt, n = 0;
    while (plat_midi_in(&pkt, 0)) {
        unsigned char msg[3];
        uint32_t st = (pkt >> 8) & 0xFFu;
        if (st == 0xF8u || st == 0xFEu)
            continue;
        msg[0] = (unsigned char)st;
        msg[1] = (unsigned char)((pkt >> 16) & 0x7Fu);
        msg[2] = (unsigned char)((pkt >> 24) & 0x7Fu);
        if (ready)
            midi_router_message(msg);
        n++;
    }
    return n;
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t t0 = plat_ticks24(), msgs;
    msgs = midi_in();
    if (!ready || !lr) {
        uint32_t i;
        for (i = 0; i < n * 2u; i++)
            lr[i] = 0;
        probe_render(msgs, (plat_ticks24() - t0) / PLAT_TICKS_PER_US);
        return;
    }
    audio_output_set_gain(0.25f * (float)master_q12 * (1.0f / 4096.0f));
    instrument_render(lr, (int)n);
    probe_render(msgs, (plat_ticks24() - t0) / PLAT_TICKS_PER_US);
}

/* Key 0 is F3. OCT- / OCT+ shift that by octaves, and stop at two either way. */
static int key_note(uint32_t k)
{
    int note = 53 + (int)k + 12 * octave;
    if (note < 0)
        note = 0;
    if (note > 127)
        note = 127;
    return note;
}

static void note_off_held(uint32_t k)
{
    int note = held_note[k];
    uint32_t status = 0x80u;
    if (note < 0)
        return;
    if (ready)
        instrument_note(focus, note, 0);
    plat_midi_send(0x08u | status << 8 | (uint32_t)note << 16, TO_USB | TO_BLE);
    held_note[k] = -1;
}

static void release_held(void)
{
    uint32_t k;
    for (k = 0; k < NKEYS; k++)
        if (keys_held & (1u << k))
            note_off_held(k);
}

static void keys_play(uint32_t keys)
{
    uint32_t k;
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(keys_held & bit)) {
            uint32_t v = touch_vel(k);
            int note = key_note(k);
            held_note[k] = (int8_t)note;
            if (ready)
                instrument_note(focus, note, (int)v);
            plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)note << 16 | v << 24, TO_USB | TO_BLE);
        } else if (!(keys & bit) && (keys_held & bit))
            note_off_held(k);
    }
    keys_held = keys;
}

static void octave_text(char *t)
{
    t[0] = octave < 0 ? '-' : '+';
    t[1] = (char)('0' + (octave < 0 ? -octave : octave));
    t[2] = 0;
}

static void octave_step(int d)
{
    int next = octave + d;
    char t[4];
    uint32_t k;
    if (next < -2)
        next = -2;
    if (next > 2)
        next = 2;
    if (next == octave)
        return;
    for (k = 0; k < NKEYS; k++)
        if (keys_held & (1u << k))
            note_off_held(k);
    octave = next;
    octave_text(t);
    app_say("OCTAVE", t);
    master_touch();
}

static int same_text(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int active_pages(void)
{
    return global ? edit_bus_pages() : edit_pages();
}

static const char *active_group(int p)
{
    return global ? edit_bus_group(p) : edit_group_name(p);
}

/* First page of a track group. The page already showing, if it is missing. */
static int track_group(const char *name)
{
    int n = edit_pages();
    int i;
    for (i = 0; i < n; i++)
        if (same_text(edit_group_name(i), name))
            return i;
    return page;
}

/* Land on the first page of the next group. Pages wrap. */
static int group_step(int from, int dir)
{
    int n = active_pages();
    const char *here = active_group(from);
    int i = from;
    int guard = n + 1;
    if (n < 1)
        return from;
    while (guard--) {
        i += dir > 0 ? 1 : -1;
        if (i >= n)
            i = 0;
        if (i < 0)
            i = n - 1;
        if (!same_text(active_group(i), here)) {
            if (dir < 0) {
                while (i > 0 && same_text(active_group(i - 1), active_group(i)))
                    i--;
            }
            return i;
        }
    }
    return from;
}

static void clamp_track(int *track)
{
    if (*track < 0)
        *track = 0;
    if (*track >= APP_SYNTH_TRACKS)
        *track = APP_SYNTH_TRACKS - 1;
}

/* The name grid. A detent walks one glyph. Space, letters, digits, hyphen. */
static const char SAVE_GLYPH[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-";

static int save_len(void)
{
    int n = 0;
    while (save_name[n])
        n++;
    return n;
}

static void save_seed(void)
{
    const char *s = "";
    int i = 0;
    int used = patch_used(save_slot);
    if (used) {
        s = patch_slot_name(save_slot);
        if (s[0] == '-' && s[1] == 0)
            s = "";
    }
    while (s[i] && i < PATCH_NAME_LEN - 1) {
        save_name[i] = s[i];
        i++;
    }
    save_name[i] = 0;
    save_at = 0;
}

static int wrap_slot(int slot)
{
    slot %= PATCH_SLOTS;
    if (slot < 0)
        slot += PATCH_SLOTS;
    return slot;
}

static void save_open(int slot)
{
    saving = 1;
    picking = 0;
    editing = 0;
    if (slot < 0)
        slot = patch_current(focus);
    if (slot < 0)
        slot = 0;
    save_slot = slot;
    save_seed();
    redraw = 1;
}

/* PRESET opens this list. The first turn lands on a slot; SEL loads it. */
static void pick_move(int detents)
{
    if (!detents)
        return;
    if (!picking) {
        int cur = patch_current(focus);
        int base = cur < 0 ? (detents > 0 ? -1 : PATCH_SLOTS) : cur;
        picking = 1;
        editing = 0;
        pick_slot = wrap_slot(base + detents);
    } else
        pick_slot = wrap_slot(pick_slot + detents);
    redraw = 1;
}

static void pick_load(void)
{
    char t[8];
    if (patch_load(focus, pick_slot) != 0) {
        app_say("LOAD", "FAIL");
        return;
    }
    int_text(pick_slot, t);
    app_say("LOAD", t);
    picking = 0;
    redraw = 1;
}

static int glyph_at(char c)
{
    int i;
    for (i = 0; SAVE_GLYPH[i]; i++)
        if (SAVE_GLYPH[i] == c)
            return i;
    return 0;
}

static void save_cycle(int detents)
{
    int n = (int)(sizeof SAVE_GLYPH - 1u);
    int len = save_len();
    int i;
    if (!detents || n < 1)
        return;
    if (save_at > len)
        save_at = len;
    if (save_at == len) {
        if (len >= PATCH_NAME_LEN - 1)
            return;
        save_name[len] = SAVE_GLYPH[0];
        save_name[len + 1] = 0;
    }
    i = glyph_at(save_name[save_at]) + detents;
    i %= n;
    if (i < 0)
        i += n;
    save_name[save_at] = SAVE_GLYPH[i];
}

static void save_move(int detents)
{
    int len = save_len();
    save_at += detents;
    if (save_at < 0)
        save_at = 0;
    if (save_at > len)
        save_at = len;
}

static void save_del(int n)
{
    if (n < 0)
        n = -n;
    while (n--) {
        int len = save_len();
        int i;
        if (save_at <= 0 || len <= 0)
            break;
        for (i = save_at - 1; i < len; i++)
            save_name[i] = save_name[i + 1];
        save_at--;
    }
}

static void save_commit(void)
{
    char t[8];
    int n = save_len();
    while (n > 0 && save_name[n - 1] == ' ')
        save_name[--n] = 0;
    if (patch_set_name(focus, save_name) != 0) {
        app_say("NAME", "BAD");
        return;
    }
    if (patch_save(focus, save_slot) != 0) {
        app_say("SAVE", "FAIL");
        return;
    }
    int_text(save_slot, t);
    app_say("SAVED", t);
    saving = 0;
    redraw = 1;
}

static void input(void)
{
    uint32_t t_in = plat_ticks24();
    uint32_t btn = plat_buttons();
    int32_t e;
    char t[8];
    static const int knob[EDIT_SLOTS] = { EN_K1, EN_K2, EN_K3, EN_K4 };
    int slot;
    touch_poll();
    keys_play(touch_keys());
    if ((btn & (1u << B_SAVE)) && !(btn_held & (1u << B_SAVE)) && ready) {
        if (saving)
            save_commit();
        else if (!global)
            save_open(picking ? pick_slot : -1);
    }
    if ((btn & (1u << B_GLO)) && !(btn_held & (1u << B_GLO))) {
        if (saving || picking) {
            saving = 0;
            picking = 0;
        } else if (global) {
            global = 0;
            master_save();
        } else {
            editing = 0;
            global = 1;
            page = 0;
        }
        redraw = 1;
    }
    if ((btn & (1u << B_EDIT)) && !(btn_held & (1u << B_EDIT))) {
        if (saving || picking) {
            saving = 0;
            picking = 0;
        } else {
            if (global) {
                global = 0;
                master_save();
            }
            editing = !editing;
            if (editing)
                page = 0;
        }
        redraw = 1;
    }
    if (editing && !global && !saving && !picking) {
        static const struct {
            int bit;
            const char *group;
        } jump[] = {
            { B_ENV, "ENV" },
            { B_LFO, "LFO" },
            { B_FX, "FX" },
        };
        int i;
        for (i = 0; i < 3; i++) {
            if ((btn & (1u << jump[i].bit)) && !(btn_held & (1u << jump[i].bit))) {
                int dest = track_group(jump[i].group);
                if (dest != page)
                    page = dest;
                redraw = 1;
            }
        }
    }
    if ((btn & (1u << B_HOME)) && !(btn_held & (1u << B_HOME)) &&
        (saving || picking || editing || global)) {
        if (saving || picking) {
            saving = 0;
            picking = 0;
        } else {
            if (global)
                master_save();
            editing = 0;
            global = 0;
        }
        redraw = 1;
    }
    if ((btn & (1u << B_OCTDN)) && !(btn_held & (1u << B_OCTDN)))
        octave_step(-1);
    if ((btn & (1u << B_OCTUP)) && !(btn_held & (1u << B_OCTUP)))
        octave_step(1);
    if ((btn & (1u << B_SEL)) && !(btn_held & (1u << B_SEL)) && ready && !saving) {
        if (picking)
            pick_load();
        else {
            int on = !strip_enabled(focus);
            strip_set_enabled(focus, on);
            patch_touch(focus);
            int_text(focus + 1, t);
            app_say(on ? "ON" : "OFF", t);
            redraw = 1;
        }
    }
    if (saving) {
        e = plat_enc(EN_SELECT);
        if (e) {
            int n = PATCH_SLOTS;
            save_slot += (int)e;
            save_slot %= n;
            if (save_slot < 0)
                save_slot += n;
            save_seed();
            redraw = 1;
        }
        e = plat_enc(EN_ALGO);
        if (e) {
            save_cycle((int)e);
            redraw = 1;
        }
        (void)plat_enc(EN_PRESET);
        e = plat_enc(EN_K3);
        if (e) {
            save_move((int)e);
            redraw = 1;
        }
        e = plat_enc(EN_K4);
        if (e) {
            save_del((int)e);
            redraw = 1;
        }
        (void)plat_enc(EN_K1);
        (void)plat_enc(EN_K2);
    } else if (picking) {
        int move = 0;
        e = plat_enc(EN_SELECT);
        if (e)
            move += (int)e;
        e = plat_enc(EN_PRESET);
        if (e)
            move += (int)e;
        if (move)
            pick_move(move);
        (void)plat_enc(EN_ALGO);
        (void)plat_enc(EN_K1);
        (void)plat_enc(EN_K2);
        (void)plat_enc(EN_K3);
        (void)plat_enc(EN_K4);
    } else {
    e = plat_enc(EN_SELECT);
    if (e) {
        if (editing || global) {
            int n = active_pages();
            if (n > 0) {
                page += (int)e;
                page %= n;
                if (page < 0)
                    page += n;
                redraw = 1;
            }
        } else {
            int next = focus + (e > 0 ? 1 : -1);
            clamp_track(&next);
            if (next != focus) {
                release_held();
                focus = next;
                redraw = 1;
            }
        }
    }
    e = plat_enc(EN_ALGO);
    if (e && ready) {
        if (editing || global) {
            int step = e > 0 ? 1 : -1;
            int left = e > 0 ? (int)e : (int)-e;
            int next = page;
            if (left > active_pages())
                left = active_pages();
            while (left--)
                next = group_step(next, step);
            if (next != page) {
                page = next;
                redraw = 1;
            }
        } else {
            int ch = strip_channel(focus) + (e > 0 ? 1 : -1);
            if (ch < 1)
                ch = 1;
            if (ch > 16)
                ch = 16;
            if (strip_set_channel(focus, ch) == 0) {
                patch_touch(focus);
                int_text(ch, t);
                app_say("CH", t);
            }
        }
    }
    e = plat_enc(EN_PRESET);
    if (e && ready && !global)
        pick_move((int)e);
    if ((editing || global) && ready) {
        for (slot = 0; slot < EDIT_SLOTS; slot++) {
            int32_t turn = plat_enc(knob[slot]);
            if (!turn)
                continue;
            if (global)
                edit_bus_nudge(page, slot, (int)turn);
            else {
                edit_nudge(focus, page, slot, (int)turn);
                patch_touch(focus);
            }
            if (global && !edit_bus_is_ble(page))
                master_touch();       /* (the BLE page keeps its own setting, in OBJ_BLESET) */
            redraw = 1;
        }
    } else {
        for (slot = 0; slot < EDIT_SLOTS; slot++)
            (void)plat_enc(knob[slot]);
    }
    }
    if (btn != btn_held)
        redraw = 1;
    btn_held = btn;
    plat_glow(1);
    plat_leds(btn | (saving ? (1u << B_SAVE) : 0u) |
                  (picking ? (1u << B_SEL) : 0u) |
                  (editing ? (1u << B_EDIT) : 0u) |
                  (global ? (1u << B_GLO) : 0u) | (octave > 0 ? (1u << B_OCTUP) : 0u) |
                  (octave < 0 ? (1u << B_OCTDN) : 0u),
              keys_held);
    probe_input((plat_ticks24() - t_in) / PLAT_TICKS_PER_US);
}

void app_input_only(void) { input(); }

static int32_t draw_clip(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c,
                         int32_t limit)
{
    char g[2];
    g[1] = 0;
    if (!s)
        return x;
    while (*s) {
        int32_t w;
        g[0] = *s++;
        w = text_w(f, g);
        if (x + w > limit)
            break;
        x = cv_text(x, y, f, g, c);
    }
    return x;
}

/* TRK 1 bass (01): track, patch name, patch number. The first slot is 01.
 * A star follows once the voice differs from that slot. The name clips so
 * the number stays on screen. */
static void draw_voice(int track, int32_t y, int32_t limit)
{
    char b[8], num[8];
    int32_t x = 8, tail = 0;
    int cur = patch_current(track);
    int dirty = patch_dirty(track);
    const char *name = patch_name(track);
    int32_t star = text_w(&FONT_B, "*");
    x = cv_text(x, y, &FONT_B, "TRK ", C_GRAY);
    int_text(track + 1, b);
    x = cv_text(x, y, &FONT_B, b, C_HI);
    if (cur >= 0) {
        int n = cur + 1;
        num[0] = ' ';
        num[1] = '(';
        if (n < 10) {
            num[2] = '0';
            int_text(n, num + 3);
        } else
            int_text(n, num + 2);
        text_cat(num, ")");
        tail = text_w(&FONT_B, num);
    }
    if (dirty)
        tail += star;
    if (name && name[0]) {
        x = cv_text(x, y, &FONT_B, " ", C_WHITE);
        x = draw_clip(x, y, &FONT_B, name, C_WHITE, limit - tail);
    }
    if (cur >= 0)
        x = cv_text(x, y, &FONT_B, num, C_WHITE);
    if (dirty)
        cv_text(x, y, &FONT_B, "*", C_HI);
}

/*  THE SCREEN
 *
 *  The look follows an Ensoniq panel of the late eighties, not a modern app:
 *  a ruled field, a label in a recessed box, the data underneath it, and a box
 *  around the value that can be changed. The rules are always drawn before the
 *  text, because a filled rule would erase a glyph that straddles the join
 *  between the two screen strips. Nothing here moves anything: every page keeps
 *  its lines, its rows and its order, so this is a skin over the same layout.
 *
 *  Layout constants, so a page does not scatter magic numbers:
 *    RULE_TOP    the line under the title bar
 *    RULE_FOOT   the line above the key hints
 *    BOX_INSET   the label box, drawn round whatever sits on the top line
 *    BAR_H       the shaded title bar
 *
 *  Only the text that changes is boxed, never a whole page: the canvas is
 *  240 px wide and a filled box is a memset of a rectangle per strip, both of
 *  which cost more than the characters they surround. */

#define RULE_TOP  40
#define RULE_FOOT 192
#define BOX_INSET 4
/*  The value boxes are ONE width, sized for the widest string the engine can
 *  print: "500.0 ms", 57 px in FONT_B (measured from its advance table). 10 px
 *  of padding makes 67. Sizing them for the common case instead is what made
 *  the longest delay time overflow its own box, and a box that changes width
 *  per value makes the column step in and out as the encoder turns.
 *
 *  Everything to the left of a box is right-aligned against it, so a shorter
 *  value must not shrink the box: that is what keeps the screen still. */
#define VALUE_BOX_W 67
#define CC_GAP      10   /* between the CC number and the value box */
#define BAR_H     20

/* A one-pixel rule across the full width. Drawn in both strips so the join
 * does not show a break; the call is cheap (cv_rect clips to the canvas). */
static void rule(int32_t y, uint16_t c)
{
    cv_rect(0, y, 240, 1, c);
}

/* A label in a recessed box: the box's own rule sits under the text, which is
 * what reads as engraved without needing a second colour. */
static void label_box(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t tc)
{
    int32_t w = text_w(f, s);
    cv_rect(x - 3, y + f->h, w + 6, 1, C_LINE);
    cv_text(x, y, f, s, tc);
}

/* A value in a box: the outline is what says "this can be turned". The fill is
 * the page background, so the box reads as a hole rather than a highlight. */
static void value_box(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t edge)
{
    cv_rect(x, y, w, h, edge);
    cv_rect(x + 1, y + 1, w - 2, h - 2, C_BLACK);
}

/*  Page chrome: the rule under the title and the rule above the hints.
 *
 *  Rules only. It must not fill the title band: several pages draw their header
 *  first and call this afterwards, and a filled band would erase the glyphs
 *  that cross it. The canvas is already black underneath. */
static void chrome(void)
{
    rule(RULE_TOP, C_LINE);
    rule(RULE_FOOT, C_LINE);
}

/*  One track, as a panel: a ruled band with the track number in a box on the
 *  left and the patch number in a box on the right, the track's state under the
 *  first and its patch name under the second. The geometry is the Ensoniq habit
 *  of putting a caption under a label and a value in a box, and it is the same
 *  two lines the old row drew, so nothing about the page has moved.
 *
 *  The focused track draws its boxes on: that is the only thing that changes
 *  when the selection moves, so the page does not jump. */
static void row(int y, int track)
{
    char n[4], ch[4], slot[8];
    int on = strip_enabled(track);
    int cur = patch_current(track);
    int dirty = patch_dirty(track);
    const char *name = patch_name(track);
    int focused = track == focus;
    uint16_t col = focused ? C_HI : C_WHITE;
    uint16_t frame = focused ? C_HI : C_LINE;
    int32_t x, w, star = text_w(&FONT_B, "*");

    /* The band. A ruled box round the focused track is the whole selection
     * cue; an unfocused one keeps only its top rule so the two bands read as
     * a stack rather than as two competing frames. */
    if (focused) {
        cv_rect(4, y - 4, 232, 42, frame);       /* two 16 px lines, 5 px pads */
        cv_rect(5, y - 3, 230, 40, C_BLACK);
    } else {
        rule(y - 5, C_LINE);
    }

    /* Left: the track number, its state, its channel and its source. */
    int_text(track + 1, n);
    int_text(strip_channel(track), ch);
    if (focused)
        value_box(10, y - 2, 14, 20, frame);
    x = cv_text(14, y, &FONT_B, n, col);
    x = cv_text(x + 6, y, &FONT_XS, "TRK", C_GRAY);
    x = cv_text(x + 10, y + 1, &FONT_XS, on ? "ON" : "OFF", on ? col : C_DIM);
    x = cv_text(x + 10, y + 1, &FONT_XS, "CH", C_GRAY);
    x = cv_text(x + 4, y + 1, &FONT_XS, ch, col);
    cv_text(x + 10, y + 1, &FONT_XS, strip_is_dco(track) ? "DCO" : "SMP", C_GRAY);

    /* Right: the patch slot in a box, the name under it. The number is
     * right-aligned so the two tracks' numbers line up as a column. */
    if (cur >= 0) {
        int_text(cur + 1, n);
        slot[0] = 0;
        if (cur + 1 < 10)
            text_cat(slot, "0");
        text_cat(slot, n);
        w = text_w(&FONT_B, slot);
        /* Inset 6 px, matching the track box on the left: a box flush to the
         * panel edge reads as a missing border. */
        value_box(230 - w - 6, y - 2, w + 6, 20, frame);
        cv_text(230 - w - 3, y, &FONT_B, slot, col);
    }
    if (name && name[0]) {
        int32_t tail = dirty ? star : 0;
        int32_t nw = text_w(&FONT_B, name);
        int32_t nx = 226 - (nw < 120 ? nw : 120) - tail;
        if (nx < 12)
            nx = 12;
        x = draw_clip(nx, y + 19, &FONT_B, name, col, 226 - tail);
    } else if (dirty) {
        x = 232 - star;
    } else {
        x = 232;
    }
    if (dirty)
        cv_text(x, y + 19, &FONT_B, "*", C_HI);
}

/* The canvas holds 240 by 144. A full frame is two strips, and a glyph
 * that crosses the join is drawn once in each strip. */
static void paint(void (*body)(void))
{
    int origin;
    for (origin = 0; origin < 240; origin += 120) {
        cv_begin(240, 120, C_BLACK);
        cv_oy = -origin;
        body();
        cv_oy = 0;
        cv_blit(0, (uint32_t)origin);
    }
}

static void draw_top(int32_t limit)
{
    draw_voice(focus, 8, limit);
}

static void draw_edit(void)
{
    char a[4], b[4], frac[8], val[12];
    int slot, pages = active_pages();
    const char *name;
    int_text(page + 1, a);
    int_text(pages, b);
    frac[0] = 0;
    text_cat(frac, a);
    text_cat(frac, "/");
    text_cat(frac, b);
    chrome();
    draw_top(232);
    if (plat_ms() < msg_until) {
        int32_t x = cv_text(8, 48, &FONT_XS, msg_a, C_WHITE);
        cv_text(x + 8, 48, &FONT_XS, msg_b, C_HI);
    } else {
        /* The group, as the page's own title: set large, with its position in
         * the page list boxed beside it and a rule under the pair. */
        int32_t x = cv_text(8, 48, &FONT_M, active_group(page), C_WHITE);
        int32_t fw = text_w(&FONT_XS, frac);
        value_box(x + 10, 54, fw + 8, 18, C_LINE);
        cv_text(x + 14, 56, &FONT_XS, frac, C_HI);
        rule(78, C_LINE);
    }
    for (slot = 0; slot < EDIT_SLOTS; slot++) {
        int src, index;
        int32_t x, y = 88 + slot * 26;
        if (global) {
            if (!edit_bus_slot(page, slot, &src, &index, &name))
                continue;
        } else if (!edit_slot(page, slot, &src, &index, &name))
            continue;
        /* Caption on the left, its value in a box on the right: the same
         * label-under-box grammar as the track panels on Home. */
        cv_text(8, y, &FONT_B, name, C_GRAY);
        edit_format(src, index, global ? edit_bus_value(page, slot) : edit_value(focus, page, slot),
                    val, (int)sizeof val);
        {
            /*  Every value box is the same width, so the column of values
             *  lines up as a column instead of stepping in and out with each
             *  string. A value too wide for it keeps its own size: clipping a
             *  number is worse than a ragged column. */
            int32_t vw = text_w(&FONT_B, val);
            int32_t bw = vw > VALUE_BOX_W - 10 ? vw + 10 : VALUE_BOX_W;
            int32_t box = 232 - bw;
            /*  Right-aligned inside the box, not centred: a right-aligned digit
             *  column is what a hardware panel does, and it stops the ones,
             *  tens and hundreds from shifting as the value changes. */
            x = box + bw - 5 - vw;
            value_box(box, y - 2, bw, 20, C_HI);
            cv_text(x, y, &FONT_B, val, C_HI);

            /*  The CC number sits to the LEFT OF THE BOX, not to the left of the
             *  value. Anchoring it to the text put it under the box's own edge
             *  as soon as the box was wider than the string, which it now
             *  always is. */
            if (edit_cc(src, index) >= 0) {
                char cc[8];
                int32_t cw;
                cc[0] = 'C';
                cc[1] = 'C';
                cc[2] = ' ';
                int_text(edit_cc(src, index), cc + 3);
                cw = text_w(&FONT_XS, cc);
                cv_text(box - CC_GAP - cw, y + 1, &FONT_XS, cc, C_DIM);
            }
        }
    }
    cv_text(8, 198, &FONT_XS, "SELECT PAGE", C_DIM);
    cv_text(104, 198, &FONT_XS, "ALGO GROUP", C_DIM);
    cv_text(8, 214, &FONT_XS, "K1-K4 TURN", C_DIM);
    cv_text(104, 214, &FONT_XS, "HOME BACK", C_DIM);
}

static void draw_home(void)
{
    char heap[16];
    int i;
    if (!ready) {
        cv_text(8, 8, &FONT_B, "DSP FAIL", C_WHITE);
        return;
    }
    chrome();
    draw_top(158);
    {
        char oct[4];
        octave_text(oct);
        /* The octave shift, boxed: it is a page-wide setting and the box is
         * how this panel says a value is turnable. */
        cv_text(168, 10, &FONT_XS, "OCT", C_GRAY);
        value_box(196, 6, 32, 20, C_HI);
        cv_text(202, 10, &FONT_XS, oct, C_HI);
    }
    for (i = 0; i < APP_SYNTH_TRACKS; i++)
        row(68 + i * 44, i);
    if (plat_ms() < msg_until) {
        int32_t x = cv_text(8, 172, &FONT_B, msg_a, C_WHITE);
        cv_text(x + 8, 172, &FONT_B, msg_b, C_HI);
    }
    /* The heap figure is a service reading, not part of the instrument: it
     * keeps its place at the foot but gets a caption so it stops reading as a
     * stray number. */
    int_text(instrument_heap_bytes(), heap);
    label_box(8, 208, &FONT_XS, "MEM", C_DIM);
    cv_text(40, 208, &FONT_XS, heap, C_DIM);
    cv_text(200, 208, &FONT_XS, "HOME", C_DIM);
}

static void draw_save(void)
{
    char n[8], line[24];
    int i, len;
    int32_t x;
    const char *stored;
    draw_top(232);
    if (plat_ms() < msg_until) {
        int32_t hx = cv_text(8, 26, &FONT_XS, msg_a, C_WHITE);
        cv_text(hx + 8, 26, &FONT_XS, msg_b, C_HI);
    } else
        cv_text(8, 26, &FONT_XS, "SAVE", C_GRAY);
    chrome();
    line[0] = 0;
    text_cat(line, "slot ");
    int_text(save_slot, n);
    text_cat(line, n);
    cv_text(8, 60, &FONT_XS, line, C_GRAY);
    /* What the slot holds now, on the right, so the overwrite is visible
     * before the name is typed. */
    stored = patch_slot_name(save_slot);
    {
        int32_t sw = text_w(&FONT_XS, stored);
        cv_text(232 - sw, 60, &FONT_XS, stored, C_DIM);
    }
    /* The name being typed, in a box: the whole point of this page. */
    len = save_len();
    {
        int32_t nw = text_w(&FONT_B, save_name[0] ? save_name : "M");
        value_box(8, 84, nw + 24, 28, C_HI);
    }
    x = 14;
    for (i = 0; i < len; i++) {
        char g[2];
        g[0] = save_name[i] == ' ' ? '_' : save_name[i];
        g[1] = 0;
        {
            int32_t gx = x;
            x = cv_text(x, 90, &FONT_B, g, i == save_at ? C_HI : C_WHITE);
            /*  The character being named gets a rule under it. A caret, not a
             *  page rule: three pixels wide and at the glyph, so it cannot be
             *  mistaken for chrome. */
            if (i == save_at)
                cv_rect(gx, 112, (x - gx > 3 ? x - gx : 3), 2, C_HI);
        }
    }
    if (save_at == len)
        cv_text(x, 90, &FONT_B, "_", C_HI);
    cv_text(8, 198, &FONT_XS, "SEL SLOT", C_DIM);
    cv_text(124, 198, &FONT_XS, "ALGO CHAR", C_DIM);
    cv_text(8, 214, &FONT_XS, "K3 MOVE", C_DIM);
    cv_text(124, 214, &FONT_XS, "K4 DEL", C_DIM);
}

static void draw_pick(void)
{
    char line[16], n[8];
    draw_top(232);
    if (plat_ms() < msg_until) {
        int32_t x = cv_text(8, 26, &FONT_XS, msg_a, C_WHITE);
        cv_text(x + 8, 26, &FONT_XS, msg_b, C_HI);
    } else
        cv_text(8, 26, &FONT_XS, "SELECT", C_GRAY);
    cv_text(8, 26, &FONT_XS, "SELECT", C_GRAY);
    line[0] = 0;
    text_cat(line, "slot ");
    int_text(pick_slot, n);
    text_cat(line, n);
    chrome();
    cv_text(8, 60, &FONT_XS, line, C_GRAY);
    /* The slot's name is the page's subject, so it gets the large face and a
     * box of its own rather than a bare line of text. */
    {
        int32_t nmw = text_w(&FONT_M, patch_slot_name(pick_slot));
        value_box(8, 84, nmw + 14, 30, C_HI);
        cv_text(15, 86, &FONT_M, patch_slot_name(pick_slot), C_WHITE);
    }
    cv_text(8, 198, &FONT_XS, "SELECT SLOT", C_DIM);
    cv_text(124, 198, &FONT_XS, "SEL LOAD", C_DIM);
    cv_text(8, 214, &FONT_XS, "HOME BACK", C_DIM);
}

static void draw_body(void)
{
    if (saving && ready)
        draw_save();
    else if (picking && ready)
        draw_pick();
    else if ((editing || global) && ready)
        draw_edit();
    else
        draw_home();
}

static void draw(void)
{
    uint32_t t0 = plat_ticks24();
    paint(draw_body);
    probe_redraw((plat_ticks24() - t0) / PLAT_TICKS_PER_US);
}

#ifdef PLAT_HOST
#include <string.h>
#include "juno_abi.h"
#include "juno_params.h"
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "editing"))
        *got = editing;
    else if (!strcmp(what, "page"))
        *got = page;
    else if (!strcmp(what, "focus"))
        *got = focus;
    else if (!strcmp(what, "saw"))
        *got = (int)(juno_abi_get_param(focus, JUNO_SAW) * 100.0f + 0.5f);
    else if (!strcmp(what, "sine"))
        *got = (int)(juno_abi_get_param(focus, JUNO_SINE) * 100.0f + 0.5f);
    else if (!strcmp(what, "enabled"))
        *got = strip_enabled(focus);
    else if (!strcmp(what, "global"))
        *got = global;
    else if (!strcmp(what, "octave"))
        *got = octave;
    else if (!strcmp(what, "key0"))
        *got = 53 + 12 * octave;
    else if (!strcmp(what, "trim"))
        *got = (int)(juno_abi_get_master_field(JUNO_MASTER_OUT_GAIN) * 10.0f + 0.5f);
    else if (!strcmp(what, "saved"))
        *got = master_dirty ? 0 : 1;
    else if (!strcmp(what, "saving"))
        *got = saving;
    else if (!strcmp(what, "slot"))
        *got = save_slot;
    else if (!strcmp(what, "used"))
        *got = patch_used(save_slot);
    else if (!strcmp(what, "pname"))
        *got = (unsigned char)patch_slot_name(save_slot)[0];
    else if (!strcmp(what, "picking"))
        *got = picking;
    else if (!strcmp(what, "pick"))
        *got = pick_slot;
    else if (!strcmp(what, "cur"))
        *got = patch_current(focus);
    else if (!strcmp(what, "dirty"))
        *got = patch_dirty(focus);
    else if (!strcmp(what, "tname"))
        *got = (unsigned char)patch_name(focus)[0];
    else if (!strcmp(what, "reverb"))
        *got = (int)(juno_abi_get_param(focus, JUNO_REVERB) * 100.0f + 0.5f);
    else
        return 0;
    return 1;
}
#endif

void app_ui_init(void)
{
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    redraw = 1;
}

/*  Bluetooth every frame: with the BLE page up and nothing connected, the
 *  scan runs (lib/btdev); what happened to a link is said once, on the
 *  message line, as the platform's own screens say it. */
static void ble_frames(void)
{
#if FM1B_BLE
    int ev;
    char code[8];
    btdev_page(global && edit_bus_is_ble(page) && !saving && !picking && !app_ble_off());
    while ((ev = btdev_event()) != BTDEV_NONE)
        app_say("BLE", btdev_word(ev));
    /*  A pairing that waits for the code the other device's user types: the
     *  six digits on the message line, said once (the screen reader reads it
     *  out), while plat_ble_passkey keeps giving that code. */
    {
        static char said[8];
        if (!ble_page_passkey(code, (int)sizeof code))
            said[0] = 0;               /* (it ended: the same code said again next time) */
        else if (!same_text(said, code)) {
            bytes_copy(said, code, (unsigned)sizeof said);
            app_say("BLE CODE", code);
        }
    }
#endif
}

int app_sysex(const uint8_t *p, uint32_t n)
{
    return probe_sysex(p, n);
}

void app_frame(void)
{
    uint32_t t0 = plat_ticks24();
    input();
    ble_frames();
    if (ble_page_changed())
        redraw = 1;
    if (msg_until && plat_ms() >= msg_until) {
        msg_until = 0;
        redraw = 1;
    }
    if (master_dirty && (int32_t)(plat_ms() - master_due) >= 0)
        master_save();
    if (ready && slots_differ())
        master_save();
    if (redraw) {
        redraw = 0;
        draw();
    }
    probe_frame((plat_ticks24() - t0) / PLAT_TICKS_PER_US);
}
