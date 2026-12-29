/* Shared room: isolate routing, control steps and the wet impulse response.
 * Only the host measurements use double precision. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "synth/engine.h"
#include "instrument.h"
#include "edit.h"
#include "factory.h"
#include "juno_abi.h"
#include "midi_router.h"
#include "mixer.h"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)
static const float zero[APP_BLOCK];

static void init(Mixer *m) {
  if (mixer_init_budget(m, APP_SR, APP_SYNTH_TRACKS, APP_BLOCK, APP_DELAY_MAX_S, 0, 1)) exit(2);
  CHECK(m->busReverb.primed && m->nstrips == 2);
}

static void render(Mixer *m, int blocks) {
  float l[APP_BLOCK], r[APP_BLOCK];
  while (blocks-- > 0) if (mixer_render(m, l, r, APP_BLOCK)) exit(2);
}

static double energy(const float *x) {
  double sum = 0;
  for (int i = 0; i < APP_BLOCK; ++i) sum += (double)x[i] * x[i];
  return sum;
}

/* The reported failure: only the dry track plays, both tracks enabled.
 * Check even above the room knee, where global limiting would change it. */
static void isolation(int live) {
  Mixer m;
  init(&m);
  int other = 1 - live;
  MixStrip *s = &m.strips[live];
  mixer_set_strip_param(&m, live, JUNO_REVERB, 0);
  mixer_set_strip_param(&m, other, JUNO_REVERB, 1);
  mixer_set_strip_param(&m, live, JUNO_VOLUME, 1);
  mixer_set_strip_param(&m, live, JUNO_UNISON, 5);
  mixer_set_strip_param(&m, live, JUNO_RELEASE, 0);
  render(&m, 120);
  mixer_note_on(&m, live + 1, 48, 1);
  float peak = 0;
  int dry = 1;
  for (int b = 0; b < 160; ++b) {
    if (b == 30) mix_strip_set_mix(&m.strips[other], JUNO_PATCH_ENABLED, 0);
    if (b == 50) mix_strip_set_mix(&m.strips[other], JUNO_PATCH_ENABLED, 1);
    if (b == 80) mixer_note_off(&m, live + 1, 48);
    render(&m, 1);
    if (energy(m.sendL) != 0 || energy(m.sendR) != 0 ||
        memcmp(m.busL, s->stageL, sizeof zero) || memcmp(m.busR, s->stageR, sizeof zero)) dry = 0;
    for (int k = 0; k < APP_BLOCK; ++k) peak = fmaxf(peak, fabsf(s->stageL[k]));
  }
  printf("dry track %d, other at 100: peak %.4f, bit-exact bypass %d\n", live+1, peak, dry);
  CHECK(peak > 0.70f && dry && energy(m.busL) + energy(m.busR) == 0);
  mixer_free(&m);
}

static void independent(void) {
  Mixer m;
  init(&m);
  mix_master_set(&m.master, JUNO_MASTER_REV_DECAY, 1, APP_SR);
  mix_master_set(&m.master, JUNO_MASTER_REV_RETURN, 0, APP_SR);
  for (int i = 0; i < 2; ++i) {
    mix_strip_set_mix(&m.strips[i], JUNO_PATCH_PAN, i ? 1 : -1);
    mixer_set_strip_param(&m, i, JUNO_REVERB, i ? 0.8f : 0.2f);
    mixer_note_on(&m, i+1, 48+7*i, 1);
  }
  render(&m, 140);
  /* Hard pan separates both inputs; return zero isolates their dry gains. */
  for (int i = 0; i < 2; ++i) {
    const float *src = i ? m.strips[1].stageR : m.strips[0].stageL;
    const float *send = i ? m.sendR : m.sendL;
    const float *bus = i ? m.busR : m.busL;
    double amount = i ? 0.8 : 0.2;
    CHECK(energy(src) > 0);
    CHECK(fabs(sqrt(energy(send)/energy(src)) - amount) < 1e-5);
    CHECK(fabs(sqrt(energy(bus)/energy(src)) - (1 - 0.75 * amount)) < 1e-5);
  }
  mix_master_set(&m.master, JUNO_MASTER_REV_RETURN, 1, APP_SR);
  render(&m, 140);
  mix_strip_set_mix(&m.strips[1], JUNO_PATCH_ENABLED, 0);
  render(&m, 1);
  CHECK(energy(m.sendR) == 0 && energy(m.sendL) > 0 && energy(m.busR) > 0);
  mixer_set_strip_param(&m, 0, JUNO_REVERB, 0);
  render(&m, 1);
  CHECK(m.strips[0].roomSend > 0 && m.strips[0].roomSend < 0.2f);
  render(&m, 140);
  CHECK(energy(m.sendL) == 0 && energy(m.sendR) == 0 && energy(m.busR) > 0);
  /* The old five-second drain would stop with the long tail still live. */
  render(&m, 1800);
  CHECK(m.roomTail > 0 && energy(m.busR) > 0);
  render(&m, 2400);
  CHECK(!m.roomTail && energy(m.busR) == 0 && !memcmp(m.busL, m.strips[0].stageL, sizeof zero));
  mixer_set_strip_param(&m, 0, JUNO_REVERB, 1);
  render(&m, 1);
  CHECK(fabs(m.strips[0].roomSend - (1.0 - exp(-APP_BLOCK/(0.020*APP_SR)))) < 1e-5);
  mixer_panic(&m);
  render(&m, 1);
  CHECK(energy(m.busL) + energy(m.busR) == 0);
  mixer_free(&m);
}

static void send_path(void) {
  Mixer m;
  init(&m);
  MixStrip *s = &m.strips[0];
  mix_strip_set_mix(s, JUNO_PATCH_LEVEL, 0.5f);
  mix_strip_set_mix(s, JUNO_PATCH_PAN, -1);
  mixer_set_strip_param(&m, 0, JUNO_VOLUME, 1);
  mixer_set_strip_param(&m, 0, JUNO_DELAY, 1);
  mixer_set_strip_param(&m, 0, JUNO_DELAY_TIME, 0);
  mixer_set_strip_param(&m, 0, JUNO_DELAY_FB, 0);
  mixer_set_strip_param(&m, 0, JUNO_REVERB, 1);
  for (int chorus = 0; chorus <= 3; chorus += 3) {
    mixer_set_strip_param(&m, 0, JUNO_CHORUS, (float)chorus);
    render(&m, 240);
    mixer_note_on(&m, 1, 52, 1);
    render(&m, 5);
    juno_engine_panic(&s->engine); /* only the echo can feed the send now */
    render(&m, 8);
    CHECK(energy(m.sendL) > 0 && energy(m.sendR) == 0);
    float err = 0;
    for (int i = 0; i < APP_BLOCK; ++i) {
      float expected = s->mono[i] * s->chorus.dryMix * MIX_SQRT2 * 1.6f * 0.95f * s->level;
      err = fmaxf(err, fabsf(m.sendL[i] - expected));
    }
    CHECK(err < 1e-6f);
    render(&m, 20);
    /* The delay low-pass can retain subnormal samples after its echo. */
    CHECK(energy(m.sendL) < 1e-20 && energy(m.busL) + energy(m.busR) > 1e-10);
  }
  mixer_free(&m);
}

static void first_send(void) {
  Mixer m;
  init(&m);
  mixer_note_on(&m, 1, 48, 1);
  render(&m, 30);
  mixer_set_strip_param(&m, 0, JUNO_REVERB, 1);
  render(&m, 1);
  /* First transition after starting dry, before the pre-delay returns. */
  double expected = 1.0 - exp(-APP_BLOCK / (0.020 * APP_SR));
  printf("first send after a dry start: %.6f, expected %.6f\n", m.strips[0].roomSend, expected);
  CHECK(fabs(m.strips[0].roomSend - expected) < 1e-5);
  float error = 0;
  for (int i = 0; i < APP_BLOCK; ++i) {
    float dry = (float)(0.25 + 0.75 * exp(-(i+1) / (0.020 * APP_SR)));
    error = fmaxf(error, fabsf(m.busL[i] - m.strips[0].stageL[i] * dry));
  }
  CHECK(error < 1e-5f);
  mixer_free(&m);
}

/* An edit must not jump the signal or clear the loops. Check the four
 * smoothed quantities, their directions and convergence. */
static void master_ramps(void) {
  Mixer m;
  init(&m);
  JunoReverb *r = &m.busReverb;
  mixer_set_strip_param(&m, 0, JUNO_REVERB, 1);
  mixer_note_on(&m, 1, 60, 1);
  render(&m, 140);
  float oldFb = r->fbNow, oldDamp = r->dampNow, oldHp = r->hpNow;
  mix_master_set(&m.master, JUNO_MASTER_REV_DECAY, 1, APP_SR);
  mix_master_set(&m.master, JUNO_MASTER_REV_DAMP, 1, APP_SR);
  mix_master_set(&m.master, JUNO_MASTER_REV_LOW_CUT, 1, APP_SR);
  mix_master_set(&m.master, JUNO_MASTER_REV_RETURN, 0, APP_SR);
  render(&m, 1);
  CHECK(oldFb < r->fbNow && r->fbNow < r->fb);
  CHECK(oldDamp > r->dampNow && r->dampNow > r->dampCoef);
  CHECK(oldHp < r->hpNow && r->hpNow < r->hpCoef);
  CHECK(fabs(r->returnNow - 0.75 * exp(-APP_BLOCK/(0.020*APP_SR))) < 1e-5);
  render(&m, 140);
  CHECK(r->returnNow == 0 && r->fbNow == r->fb && r->hpNow == r->hpCoef && r->dampNow == r->dampCoef);
  CHECK(energy(m.sendL) > 0 && energy(m.busL) == 0.0625 * energy(m.strips[0].stageL));
  mixer_free(&m);
}

/* Excite the room with a low-level sine, then measure only the return.
 * Use the same frequency for each A/B, below the limiter knee. */
static double wet_power(float hz, float damp, float lowCut, float gain) {
  JunoReverb r;
  if (juno_reverb_init(&r, APP_SR)) exit(2);
  juno_reverb_set_tone(&r, damp, lowCut);
  juno_reverb_set_return(&r, gain);
  juno_reverb_reset(&r);
  float send[APP_BLOCK], l[APP_BLOCK], right[APP_BLOCK];
  double power = 0;
  for (int b = 0; b < 600; ++b) {
    for (int i = 0; i < APP_BLOCK; ++i)
      send[i] = (float)(0.01 * sin(6.283185307179586 * hz * (b * APP_BLOCK + i) / APP_SR));
    juno_reverb_process(&r, zero, zero, l, right, APP_BLOCK, send, send);
    if (b >= 300) power += energy(l) + energy(right);
  }
  juno_reverb_free(&r);
  return power;
}

static void wet_controls(void) {
  double bright = wet_power(5000, 0, 0.5f, 1);
  double dark = wet_power(5000, 1, 0.5f, 1);
  double bass = wet_power(60, 0.5f, 0, 1);
  double cut = wet_power(60, 0.5f, 1, 1);
  double half = wet_power(60, 0.5f, 0, 0.5f);
  CHECK(bright > 0 && dark > 0 && dark < bright * 0.25);
  CHECK(bass > 0 && cut > 0 && cut < bass * 0.25);
  CHECK(fabs(half / bass - 0.25) < 1e-5);
  CHECK(wet_power(60, 0.5f, 0, 0) == 0);
  printf("Damp sweep at 5 kHz %.2f dB, Low Cut sweep at 60 Hz %.2f dB, half return %.2f dB\n",
         10 * log10(dark / bright), 10 * log10(cut / bass), 10 * log10(half / bass));
}

static void cc(int channel, int id, int value) {
  unsigned char msg[] = {(unsigned char)(0xb0 + channel - 1), (unsigned char)id, (unsigned char)value};
  midi_router_message(msg);
}

static void controls(void) {
  if (instrument_init()) exit(2);
  const char *names[] = {"Decay", "Damp", "Low Cut", "Return"};
  const char *labels[] = {"1.10 s", "50", "100 Hz", "75"};
  const char *lo[] = {"0.30 s", "0", "20 Hz", "0"};
  const char *hi[] = {"4.00 s", "100", "500 Hz", "100"};
  CHECK(edit_bus_pages() == 5 && !strcmp(edit_bus_group(3), "REVERB") && !strcmp(edit_bus_group(4), "BLE"));
  float saved[4];
  for (int i = 0; i < 4; ++i) {
    int src, id;
    const char *name;
    char text[12];
    if (!edit_bus_slot(3, i, &src, &id, &name)) exit(2);
    CHECK(src == EDIT_MASTER && id == JUNO_MASTER_REV_DECAY+i && !strcmp(name, names[i]));
    CHECK(edit_cc(src, id) == -1 && edit_bus_value(3, i) == juno_abi_master_field_default(id));
    edit_format(src, id, edit_bus_value(3, i), text, sizeof text);
    printf("GLO K%d %s %s\n", i+1, name, text);
    CHECK(!strcmp(text, labels[i]));
    edit_bus_nudge(3, i, -64);
    edit_format(src, id, edit_bus_value(3, i), text, sizeof text);
    CHECK(!strcmp(text, lo[i]));
    edit_bus_nudge(3, i, 64);
    edit_format(src, id, edit_bus_value(3, i), text, sizeof text);
    CHECK(!strcmp(text, hi[i]));
    edit_bus_nudge(3, i, -7-i);
    saved[i] = edit_bus_value(3, i);
  }
  cc(1, 92, 32); cc(2, 92, 64);
  CHECK(juno_abi_get_param(0, JUNO_REVERB) == 32.0f/127 && juno_abi_get_param(1, JUNO_REVERB) == 64.0f/127);
  CHECK(!edit_apply_cc(0, 93, 127));
  juno_abi_set_midi_channel(1, 1);
  cc(1, 92, 0); cc(1, 93, 88);
  CHECK(juno_abi_get_param(0, JUNO_REVERB) == 0 && juno_abi_get_param(1, JUNO_REVERB) == 0);
  for (int i = 0; i < JUNO_NPARAMS; ++i) CHECK(strcmp(juno_abi_param_name(i), "reverbDecay"));
  /* Recall on the silent strip as a low sine sustains on its neighbour.
   * With no previous send, the first return cannot yet have arrived. */
  juno_abi_set_param(0, JUNO_SAW, 0); juno_abi_set_param(0, JUNO_PULSE, 0);
  juno_abi_set_param(0, JUNO_SUB, 0); juno_abi_set_param(0, JUNO_SINE, 1);
  juno_abi_set_param(0, JUNO_SUSTAIN, 1);
  juno_abi_set_midi_channel(1, 2);
  juno_abi_note_on(1, 36, 1);
  for (int i = 0; i < 24; ++i) CHECK(!juno_abi_render(APP_BLOCK));
  float prev = juno_abi_out_l()[APP_BLOCK-1];
  float p[JUNO_NPARAMS];
  factory_params(1, p);
  CHECK(factory_name(1) && p[JUNO_REVERB] == 0.4f);
  p[JUNO_RESERVED_37] = 1; /* old stored patch decay is ignored */
  CHECK(!juno_abi_program_change(1, p, NULL));
  for (int i = 0; i < 4; ++i) CHECK(edit_bus_value(3, i) == saved[i]);
  CHECK(!juno_abi_render(APP_BLOCK));
  float jump = fabsf(juno_abi_out_l()[0] - prev);
  printf("patch on other strip: previous %.7f, step %.7f\n", prev, jump);
  CHECK(fabsf(prev) > 0.02f && jump < 0.005f);
  /* Disabling the other strip must not reset this note. */
  prev = juno_abi_out_l()[APP_BLOCK-1];
  juno_abi_set_strip_enabled(1, 0);
  CHECK(!juno_abi_render(APP_BLOCK));
  jump = fabsf(juno_abi_out_l()[0] - prev);
  CHECK(jump < 0.005f);
  instrument_shutdown();
}

/* Reverse-integrate the stereo wet impulse response. T60 starts at the
 * impulse, including pre-delay. Probe beyond the mixer drain interval. */
static double decay(float knob, float damp, float cut) {
  enum { N = (16 * APP_SR / APP_BLOCK) * APP_BLOCK };
  JunoReverb r;
  float l[APP_BLOCK], right[APP_BLOCK], send[APP_BLOCK] = {0};
  double *tail = calloc(N + 1, sizeof *tail);
  if (!tail || juno_reverb_init(&r, APP_SR)) exit(2);
  juno_reverb_set_return(&r, 1);
  juno_reverb_set_tone(&r, damp, cut);
  float nominal = juno_reverb_set_decay(&r, knob);
  CHECK(fabs(nominal - 0.30 * pow(4.0/0.30, knob)) < 1e-5);
  CHECK(r.fb > 0 && r.fb < 0.96f);
  for (int b = 0; b < 120; ++b)
    juno_reverb_process(&r, zero, zero, l, right, APP_BLOCK, zero, zero);
  send[0] = 0.01f;
  for (int off = 0; off < N; off += APP_BLOCK) {
    juno_reverb_process(&r, zero, zero, l, right, APP_BLOCK, send, send);
    send[0] = 0;
    for (int i = 0; i < APP_BLOCK; ++i)
      tail[off+i] = (double)l[i]*l[i] + (double)right[i]*right[i];
  }
  for (int i = N - 1; i >= 0; --i) tail[i] += tail[i+1];
  CHECK(isfinite(tail[0]) && tail[0] > 0);
  int n = 0;
  while (n < N && tail[n] > tail[0]*1e-6) ++n;
  double t = (double)n / APP_SR;
  printf("decay %.2f damp %.2f cut %.2f nominal %.4f s, wet -60 dB %.4f s, energy at 10 s %.2f dB\n",
         knob, damp, cut, nominal, t, 10 * log10(tail[10*APP_SR] / tail[0]));
  CHECK(n > 0 && n < N && tail[10*APP_SR] < tail[0]*1e-10);
  /* Decay describes the room at the default filter settings. Allow for
   * the first reflection and for the damped network's multiple paths. */
  if (damp == 0.5f && cut == 0.5f) CHECK(fabs(t - nominal) < 0.10);
  free(tail);
  juno_reverb_free(&r);
  return t;
}

/* Hardware symptom: a short G4 left a near-antiphase 395 Hz ring. Test
 * the wet path alone at four modulation phases, with no synth or USB.
 * The ratio is Hann-windowed power in 393..397 Hz / all stereo power. */
static void g4_tail(void) {
  const double tau = 6.283185307179586;
  const int warm[] = {0, 121, 350, 549};
  double share = 0, corr = 0, worst = 0;
  for (int pass = 0; pass < 8; ++pass) {
    JunoReverb room;
    if (juno_reverb_init(&room, APP_SR)) exit(2);
    juno_reverb_set_decay(&room, 1);
    juno_reverb_set_return(&room, 1);
    juno_reverb_set_tone(&room, pass < 4 ? 0 : 0.5f, 0.5f);
    juno_reverb_latch(&room);
    float l[APP_BLOCK], r[APP_BLOCK], send[APP_BLOCK];
    for (int b = 0; b < warm[pass % 4]; ++b)
      juno_reverb_process(&room, zero, zero, l, r, APP_BLOCK, zero, zero);
    double re[2][5] = {{0}}, im[2][5] = {{0}};
    double ll = 0, rr = 0, lr = 0, total = 0;
    for (int off = 0; off < APP_SR * 3 / 2; off += APP_BLOCK) {
      for (int k = 0; k < APP_BLOCK; ++k) {
        int n = off + k;
        double env = fmin(1, fmin(n / 160.0, (0.15 * APP_SR - n) / 220.0));
        send[k] = (float)(0.01 * fmax(env, 0) * sin(tau * 392 * n / APP_SR));
      }
      juno_reverb_process(&room, zero, zero, l, r, APP_BLOCK, send, send);
      for (int k = 0; k < APP_BLOCK; ++k) {
        int i = off + k - APP_SR/2;
        if (i < 0 || i >= APP_SR) continue;
        double a = l[k], b = r[k];
        ll += a*a; rr += b*b; lr += a*b;
        double w = 0.5 - 0.5*cos(tau * i / (APP_SR - 1));
        total += w*w*(a*a + b*b);
        for (int j = 0; j < 5; ++j) {
          double angle = tau * (393 + j) * i / APP_SR;
          double u = w*cos(angle), v = w*sin(angle);
          re[0][j] += a*u; im[0][j] += a*v;
          re[1][j] += b*u; im[1][j] += b*v;
        }
      }
    }
    double band = 0;
    for (int ch = 0; ch < 2; ++ch)
      for (int j = 0; j < 5; ++j)
        band += re[ch][j]*re[ch][j] + im[ch][j]*im[ch][j];
    CHECK(isfinite(total) && total > 1e-10 && ll > 0 && rr > 0);
    double q = 2 * band / (APP_SR * total);
    share += q;
    worst = fmax(worst, q);
    corr += fabs(lr / sqrt(ll*rr));
    CHECK((ll + rr + 2*lr) > 0.4 * (ll + rr)); /* mono power loss < 7 dB */
    juno_reverb_free(&room);
  }
  printf("G4 wet tail: 395 Hz mean %.2f%% worst %.2f%%, mean |L/R correlation| %.3f\n",
         100*share/8, 100*worst, corr/8);
  CHECK(share/8 < 0.40 && worst < 0.65 && corr/8 < 0.35);
}

/* Uneven blocks must not restart an oscillator or hold the tap still. */
static void room_chunks(void) {
  JunoReverb a, b;
  if (juno_reverb_init(&a, APP_SR) || juno_reverb_init(&b, APP_SR)) exit(2);
  float x[APP_BLOCK], l[APP_BLOCK], r[APP_BLOCK], p[APP_BLOCK], q[APP_BLOCK];
  int same = 1;
  for (int j = 0; j < 1200; ++j) {
    for (int k = 0; k < APP_BLOCK; ++k) x[k] = k == j % APP_BLOCK ? 0.01f : 0;
    juno_reverb_process(&a, zero, zero, l, r, APP_BLOCK, x, zero);
    int n = 1 + j % (APP_BLOCK - 1);
    juno_reverb_process(&b, zero, zero, p, q, n, x, zero);
    juno_reverb_process(&b, zero, zero, p+n, q+n, APP_BLOCK-n, x+n, zero);
    if (memcmp(l, p, sizeof l) || memcmp(r, q, sizeof r)) same = 0;
  }
  CHECK(same && energy(l) + energy(r) > 0);
  juno_reverb_reset(&a);
  double leftover = 0;
  for (int j = 0; j < 100; ++j) {
    juno_reverb_process(&a, zero, zero, l, r, APP_BLOCK, zero, zero);
    leftover += energy(l) + energy(r);
  }
  CHECK(leftover == 0);
  juno_reverb_free(&a); juno_reverb_free(&b);
}

int main(void) {
  g4_tail(); room_chunks();
  isolation(0); isolation(1); independent(); send_path();
  first_send(); master_ramps(); wet_controls(); controls();
  double last = 0;
  for (int i = 0; i <= 4; ++i) {
    double t = decay((float)i / 4, 0.5f, 0.5f);
    CHECK(t > last);
    last = t;
  }
  CHECK(last > 3.9 && last < 4.1);
  double bright = decay(1, 0, 0);
  double dark = decay(1, 1, 1);
  CHECK(dark < last && last < bright);
  printf("Shared room failures: %d\n", failures);
  return failures != 0;
}
