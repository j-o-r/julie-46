/*  Host reverb take. One voice, F3, then the same fast repeats with the
 *  reverb off and with the reverb at full decay. The patch is set here
 *  and put back afterwards. The device does not run this.
 *
 *  Time is samples at 44100, stepped in the 128-sample blocks the device
 *  renders. Every mark below is a multiple of that block.
 *
 *    0.19 s   silence
 *    0.50 s   one note, reverb off
 *    0.19 s   silence
 *    4.00 s   sixteenths at 120, reverb off
 *    0.37 s   silence
 *    4.00 s   the same sixteenths, reverb 100, decay 100
 *    4.00 s   tail
 */
#include "selftest.h"
#include "juno_abi.h"
#include "juno_params.h"
#include "juno_state.h"
#include "strip.h"

enum {
    BLK  = 128,
    STEP = 43 * BLK,     /* 124.8 ms, a sixteenth at 120 */
    GATE = 22 * BLK,     /* note held for half of that */
    SIL  = 64 * BLK,
    HOLD = 172 * BLK,    /* the single reference note */
    REPS = 32,
    TAIL = 1376 * BLK,
    NOTE = 53            /* F3, the low key */
};

static volatile int req;
static volatile int run;
static volatile int done_pulse;
static int stop_after;
static int clock;
static int note_down;

static float saved_param[JUNO_NPARAMS];
static float saved_master[JUNO_MASTER_NFIELDS];
static float saved_level;
static float saved_en0;
static float saved_en1;

static int dry_at(void) { return SIL + HOLD + SIL; }
static int wet_at(void) { return dry_at() + REPS * STEP + 2 * SIL; }
static int total(void)  { return wet_at() + REPS * STEP + TAIL; }

static void note_on(void) {
    strip_note(0, NOTE, 127);
    note_down = 1;
}

static void note_off(void) {
    if (!note_down) return;
    strip_note(0, NOTE, 0);
    note_down = 0;
}

static void setup(void) {
    int i;
    for (i = 0; i < JUNO_NPARAMS; i++)
        saved_param[i] = juno_abi_get_param(0, i);
    for (i = 0; i < JUNO_MASTER_NFIELDS; i++)
        saved_master[i] = juno_abi_get_master_field(i);
    saved_level = juno_abi_get_patch_field(0, JUNO_PATCH_LEVEL);
    saved_en0 = juno_abi_get_patch_field(0, JUNO_PATCH_ENABLED);
    saved_en1 = juno_abi_get_patch_field(1, JUNO_PATCH_ENABLED);

    juno_abi_panic();
    juno_abi_set_strip_enabled(0, 1);
    juno_abi_set_strip_enabled(1, 0);
    juno_abi_set_strip_level(0, 1.0f);
    for (i = 0; i < JUNO_NPARAMS; i++)
        juno_abi_set_param(0, i, juno_param_default[i]);
    juno_abi_set_param(0, JUNO_REVERB, 0.0f);
    for (i = 0; i < JUNO_MASTER_NFIELDS; i++)
        juno_abi_set_master_field(i, juno_master_field_default[i]);
    juno_abi_set_master_field(JUNO_MASTER_REV_DECAY, 1.0f);
    juno_abi_set_master_field(JUNO_MASTER_REV_RETURN, 1.0f);
    note_down = 0;
    clock = 0;
}

static void restore(void) {
    int i;
    note_off();
    juno_abi_panic();
    for (i = 0; i < JUNO_NPARAMS; i++)
        juno_abi_set_param(0, i, saved_param[i]);
    for (i = 0; i < JUNO_MASTER_NFIELDS; i++)
        juno_abi_set_master_field(i, saved_master[i]);
    juno_abi_set_strip_level(0, saved_level);
    juno_abi_set_strip_enabled(0, saved_en0 >= 0.5f);
    juno_abi_set_strip_enabled(1, saved_en1 >= 0.5f);
}

static void repeats(int at, int origin) {
    int local;
    if (at < origin || at >= origin + REPS * STEP) return;
    local = at - origin;
    if (local % STEP == 0) note_on();
    if (local % STEP == GATE) note_off();
}

static void service(int at) {
    if (at == SIL) note_on();
    if (at == SIL + HOLD) note_off();
    repeats(at, dry_at());
    if (at == wet_at()) juno_abi_set_param(0, JUNO_REVERB, 1.0f);
    repeats(at, wet_at());
}

void selftest_begin(void) {
    if (req || run) return;
    req = 1;
}

int selftest_busy(void) { return req || run; }

int selftest_take_done(void) {
    if (!done_pulse) return 0;
    done_pulse = 0;
    return 1;
}

void selftest_before(int frames) {
    if (req) {
        req = 0;
        setup();
        run = 1;
    }
    if (!run || frames <= 0) return;
    service(clock);
    clock += frames;
    if (clock >= total()) stop_after = 1;
}

void selftest_after(void) {
    if (!stop_after) return;
    stop_after = 0;
    restore();
    run = 0;
    done_pulse = 1;
}
