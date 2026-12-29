/* SPDX-License-Identifier: MPL-2.0 */
/*  The watchdog probe: what the audio interrupt and the main loop were doing
 *  before the FM-1 reset itself.
 *
 *  fm1-base's own readout cannot say: a watchdog reset writes no crash record
 *  (fm1_crash stays invalid, so no debug-stats snapshot either), and
 *  fm1b_dbg.stage only samples the main loop. So this keeps, in .noinit (it
 *  survives a watchdog reset), the numbers that separate the two candidates:
 *
 *    isr_max_msgs   the most MIDI messages one audio interrupt dispatched
 *                   (app_render drains the input queue; a burst of them is
 *                   work inside the interrupt, above every other)
 *    isr_max_us     the longest app_render, from ticks to ticks
 *    frame_max_us   the longest app_frame pass (the main loop's)
 *    renders, msgs  totals since the record began
 *    resets         boots that found a record already (a watchdog reset)
 *
 *  Read with F0 7D 4C 50 F7 ("LP"): one ASCII frame, F0 7D 4C 50 <text> F7.
 *  F0 7D 4C 50 43 4C 52 F7 ("LPCLR") clears it. No flash is written: it costs
 *  a few loads in the render, one subtraction a frame. APP_SYSEX (app.h)
 *  gives it the readout. */
#include "probe.h"

#include "plat.h"
#include "app.h"

/*  The host unit tests (tests/*.c) link no platform: there the probe is nothing
 *  but its own record, so the test binaries still build. The build on fm1-base
 *  (device and simulator, with a platform) has the real thing. */
#if !defined(PLAT_HOST) && !defined(FM1B_BUILD)
#define PROBE_OFF 1
#define PROBE_KEEP
#endif
#ifndef PROBE_OFF
#ifndef PLAT_HOST
#define PROBE_KEEP __attribute__((section(".noinit")))
#else
#define PROBE_KEEP
#endif
#endif

#define PROBE_MAGIC 0x50524F42u    /* "PROB" */
#define PROBE_SET   0x33505242u    /* "BRP3": the layout below (a new one is another number) */

typedef struct {
    uint32_t magic, set;
    uint32_t isr_max_msgs;
    uint32_t isr_max_us;
    uint32_t frame_max_us;
    uint32_t input_max_us;         /* longest input() pass: the stage the watchdog names */
    uint32_t redraw_max_us;        /* longest draw() */
    uint32_t renders, msgs, frames, inputs, redraws, saves;
    uint32_t boot_ms;
    uint32_t resets;
    uint32_t last_ms;              /* plat_ms at the last render, for a gap across a reset */
    uint32_t save_max_us;          /* longest master_save() (a flash write) */
} probe_rec;
static probe_rec pr PROBE_KEEP;
static int pr_ok;
#ifndef PROBE_OFF
static uint32_t pr_isr_last_us;
#endif

#ifdef PROBE_OFF
void probe_boot(void) {}
void probe_render(uint32_t msgs, uint32_t us) { (void)msgs; (void)us; }
void probe_frame(uint32_t us) { (void)us; }
void probe_input(uint32_t us) { (void)us; }
void probe_redraw(uint32_t us) { (void)us; }
void probe_save(uint32_t us) { (void)us; }
int probe_sysex(const uint8_t *p, uint32_t n) { (void)p; (void)n; return 0; }
#else
void probe_boot(void)
{
    if (pr.magic != PROBE_MAGIC || pr.set != PROBE_SET) {
        pr.magic = PROBE_MAGIC;
        pr.set = PROBE_SET;
        pr.isr_max_msgs = pr.isr_max_us = pr.frame_max_us = 0;
        pr.renders = pr.msgs = pr.frames = 0;
        pr.resets = 0;
    } else {
        pr.resets++;               /* the record was already there: a reset, not a power-on */
    }
    pr.input_max_us = pr.redraw_max_us = pr.save_max_us = 0;
    pr.inputs = pr.redraws = pr.saves = 0;
    pr.boot_ms = plat_ms();
    pr.last_ms = 0;
    pr_ok = 1;
}

void probe_render(uint32_t msgs, uint32_t us)
{
    if (!pr_ok)
        return;
    pr.renders++;
    pr.msgs += msgs;
    if (msgs > pr.isr_max_msgs)
        pr.isr_max_msgs = msgs;
    if (us > pr.isr_max_us)
        pr.isr_max_us = us;
    pr.last_ms = plat_ms();
    pr_isr_last_us = us;
}

void probe_frame(uint32_t us)
{
    if (!pr_ok)
        return;
    pr.frames++;
    if (us > pr.frame_max_us)
        pr.frame_max_us = us;
}

void probe_input(uint32_t us)
{
    if (!pr_ok)
        return;
    pr.inputs++;
    if (us > pr.input_max_us)
        pr.input_max_us = us;
}

void probe_redraw(uint32_t us)
{
    if (!pr_ok)
        return;
    pr.redraws++;
    if (us > pr.redraw_max_us)
        pr.redraw_max_us = us;
}

void probe_save(uint32_t us)
{
    if (!pr_ok)
        return;
    pr.saves++;
    if (us > pr.save_max_us)
        pr.save_max_us = us;
}

/*  the readout: "resets N msgs M isrmax K isrus U framemax F renders RN msgs MN" */
static int pr_dec(char *b, int i, int cap, uint32_t v)
{
    char t[12];
    int n = 0;
    do {
        t[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v && n < 11);
    while (n && i < cap - 1)
        b[i++] = t[--n];
    return i;
}

static int pr_str(char *b, int i, int cap, const char *s)
{
    while (*s && i < cap - 1)
        b[i++] = *s++;
    return i;
}

int probe_sysex(const uint8_t *p, uint32_t n)
{
    char b[224];
    int i = 0;
    static const char *const TAG = "LP";        /* F0 7D 4C 50 -> p = 7D 4C 50 */
    uint8_t f[240];
    uint32_t k = 0;
    if (n < 3u || p[0] != 0x7Du || p[1] != 0x4Cu || p[2] != 0x50u)
        return 0;
    (void)TAG;
    if (n >= 7u && p[3] == 0x43u && p[4] == 0x4Cu && p[5] == 0x52u) {
        pr.magic = 0;              /* clear: the next boot starts again */
        pr_ok = 0;
        b[i++] = 'c', b[i++] = 'l', b[i++] = 'e', b[i++] = 'a', b[i++] = 'r';
        b[i++] = 'e', b[i++] = 'd';
    } else {
        i = pr_str(b, i, (int)sizeof b, "resets ");
        i = pr_dec(b, i, (int)sizeof b, pr.resets);
        i = pr_str(b, i, (int)sizeof b, " isrmaxmsgs ");
        i = pr_dec(b, i, (int)sizeof b, pr.isr_max_msgs);
        i = pr_str(b, i, (int)sizeof b, " isrmaxus ");
        i = pr_dec(b, i, (int)sizeof b, pr.isr_max_us);
        i = pr_str(b, i, (int)sizeof b, " isrlastus ");
        i = pr_dec(b, i, (int)sizeof b, pr_isr_last_us);
        i = pr_str(b, i, (int)sizeof b, " framemaxus ");
        i = pr_dec(b, i, (int)sizeof b, pr.frame_max_us);
        i = pr_str(b, i, (int)sizeof b, " inputmaxus ");
        i = pr_dec(b, i, (int)sizeof b, pr.input_max_us);
        i = pr_str(b, i, (int)sizeof b, " savemaxus ");
        i = pr_dec(b, i, (int)sizeof b, pr.save_max_us);
        i = pr_str(b, i, (int)sizeof b, " saves ");
        i = pr_dec(b, i, (int)sizeof b, pr.saves);
        i = pr_str(b, i, (int)sizeof b, " redrawmaxus ");
        i = pr_dec(b, i, (int)sizeof b, pr.redraw_max_us);
        i = pr_str(b, i, (int)sizeof b, " redraws ");
        i = pr_dec(b, i, (int)sizeof b, pr.redraws);
        i = pr_str(b, i, (int)sizeof b, " renders ");
        i = pr_dec(b, i, (int)sizeof b, pr.renders);
        i = pr_str(b, i, (int)sizeof b, " msgs ");
        i = pr_dec(b, i, (int)sizeof b, pr.msgs);
        i = pr_str(b, i, (int)sizeof b, " upms ");
        i = pr_dec(b, i, (int)sizeof b, pr.boot_ms);
    }
    b[i] = 0;
    f[k++] = 0xF0; f[k++] = 0x7Du; f[k++] = 0x4Cu; f[k++] = 0x50u;
    for (uint32_t j = 0; j < (uint32_t)i && k < sizeof f - 1u; j++)
        f[k++] = (uint8_t)b[j];
    f[k++] = 0xF7u;
    (void)plat_sysex_send(f, k);
    return 1;
}
#endif
