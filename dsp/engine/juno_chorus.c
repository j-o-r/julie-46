/* juno_chorus.c — BBD-style chorus, port of Chorus in juno-dsp.js.
 *
 * Two independent BBD lines, as on the hardware: I and II sweep their own
 * delay modulators around their own centre delays. Sharing one line made I+II
 * read two taps out of the same audio, which is why I+II used to sound like I.
 *
 * WRITE-POINTER CONVENTION (inherited from the reference, deliberately):
 * `w` is a LOCAL inside process(), and read() takes it as an argument. Do not
 * read the write pointer from the struct inside the sample loop: process() only
 * publishes it back when the block is done, so a helper reading the struct
 * returns the same position for all samples of the block and the output becomes
 * a zero-order hold at the block rate. That bug has been shipped twice upstream.
 */
#include <math.h>
#include <stdlib.h>
#include "juno.h"
#include "juno_params.h"
#ifdef JULIE46_DEVICE
#include "plat.h"   /* PLAT_FAR: the sample loop is in RAM, beside the room */
#define CH_INLINE __attribute__((always_inline)) static inline
#else
#define CH_INLINE static inline
#endif

int juno_chorus_init(JunoChorus *c, float sr) {
#ifdef JULIE46_DEVICE
  /* Half-rate BBD: the wet path is already 2.5 kHz, and mode 3 plus the
   * room sat on the 2.90 ms block. Dry is restored at the audio rate. */
  const float chorusSr = sr * 0.5f;
#else
  const float chorusSr = sr;
#endif
  c->sr = chorusSr;
  c->halfMono = c->halfL = c->halfR = NULL;
  c->halfCap = 0;
  /* The deepest tap is 4.0 + 2.1 ms. Keep both lines independent,
   * with room for interpolation: 512 samples at 44.1 kHz, at least
   * 8 ms even when a host uses a higher sample rate. */
  c->size = (int)juno_ceilf(chorusSr * 0.008f);
  if (c->size < 512) c->size = 512;
  c->bufA = (float *)calloc((size_t)c->size, sizeof(float));
  c->bufB = (float *)calloc((size_t)c->size, sizeof(float));
  if (!c->bufA || !c->bufB) { juno_chorus_free(c); return JUNO_ERR; }
  c->w = 0;
  c->phaseA = JUNO_SC(0.0f);
  c->phaseB = JUNO_SC(0.0f);
  c->lpL = JUNO_SC(0.0f);
  c->lpR = JUNO_SC(0.0f);
  c->mode = 3;
  c->mixA = JUNO_SC(0.0f);
  c->mixB = JUNO_SC(0.0f);
  c->dryMix = JUNO_SC(1.0f);             /* starts fully dry, matching mode 0 */
  /*  2.5 kHz on the wet path only. A 7 kHz copy of a pulse still has an edge,
   *  and the sweep stacks that edge on the dry note as a tick. */
  c->lpCoef = (juno_s)(1.0f - fm_expf(-JUNO_TAU * 2500.0f / chorusSr));
  c->baseA = (juno_s)(4.0e-3f * chorusSr);
  c->baseB = (juno_s)(3.4e-3f * chorusSr);
#ifdef JULIE46_DEVICE
  c->halfCap = 128;
  c->halfMono = (float *)calloc((size_t)c->halfCap, sizeof(float));
  c->halfL = (float *)calloc((size_t)c->halfCap, sizeof(float));
  c->halfR = (float *)calloc((size_t)c->halfCap, sizeof(float));
  if (!c->halfMono || !c->halfL || !c->halfR) {
    juno_chorus_free(c);
    return JUNO_ERR;
  }
#endif
  c->primed = 1;
  return JUNO_OK;
}

void juno_chorus_free(JunoChorus *c) {
  free(c->bufA); c->bufA = NULL;
  free(c->bufB); c->bufB = NULL;
  free(c->halfMono); c->halfMono = NULL;
  free(c->halfL); c->halfL = NULL;
  free(c->halfR); c->halfR = NULL;
  c->halfCap = 0;
  c->primed = 0;
}

void juno_chorus_set_mode(JunoChorus *c, int m) {
  if (m != c->mode) {
    c->mode = m;
    /* do NOT clear the delay lines: switching a BBD line does not erase the
       bucket contents, and zeroing them puts a hole in the tail */
  }
}

/*  Sine of a phase in turns (0..1). The polynomial is fm_sin_pi's, copied
 *  here so the RAM loop does not call the out-of-line copy in flash. */
CH_INLINE juno_s chorus_sin(juno_s turns) {
  juno_s x = turns >= JUNO_SC(0.5f) ? turns - JUNO_SC(1.0f) : turns;
  juno_s x2, p;
  x *= JUNO_SC(6.283185307179586f);
  x2 = x * x;
  p = JUNO_SC(1.345176048e-10f);
  p = p * x2 - JUNO_SC(2.467706523e-08f);
  p = p * x2 + JUNO_SC(2.752946668e-06f);
  p = p * x2 - JUNO_SC(1.984015614e-04f);
  p = p * x2 + JUNO_SC(8.333310417e-03f);
  p = p * x2 - JUNO_SC(1.666666459e-01f);
  p = p * x2 + JUNO_SC(9.999999946e-01f);
  return p * x;
}

/*  Same curve as juno_fast_tanh. Copied so the RAM loop does not call the
 *  out-of-line copy in flash. */
CH_INLINE float chorus_tanh(float x) {
  float x2;
  if (x < -3.0f) return -1.0f;
  if (x > 3.0f) return 1.0f;
  x2 = x * x;
  return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

/* Linear-interpolated tap at `delaySamples` behind the write pointer `w`.
 * Inlined into the RAM loop: a call out to flash from there does not reach. */
CH_INLINE float chorus_read(const float *buf, int size, int w, juno_s delaySamples) {
  juno_s pos = (juno_s)w - delaySamples;
  while (pos < JUNO_SC(0.0f)) pos += (juno_s)size;
  int i0 = (int)pos;
  juno_s frac = pos - (juno_s)i0;
  int a = i0 % size;
  int b = (i0 + 1) % size;
  float fa = buf[a], fb = buf[b];
  return fa + (float)frac * (fb - fa);
}

/*  Runs from RAM on the device, in the same block as the room. exp stays in
 *  the caller: a call from this loop back to flash does not reach. */
#ifdef JULIE46_DEVICE
__attribute__((section(".app_ram")))
#endif
static void chorus_run(JunoChorus *c, const float *mono, int n,
                       float *outL, float *outR,
                       juno_s mixRate, juno_s glide,
                       juno_s tgtDry, juno_s tgtMixA, juno_s tgtMixB) {
  const float sr = c->sr;
  int i;
  juno_s mixA = c->mixA, mixB = c->mixB;
  juno_s dryMix = c->dryMix;
  juno_s dA = c->phaseA, dB = c->phaseB;
  const juno_s incA = (juno_s)(0.51f / sr), incB = (juno_s)(0.83f / sr);
  const juno_s tgtA = (juno_s)(4.0e-3f * sr), tgtB = (juno_s)(3.4e-3f * sr);
  const juno_s depthA = (juno_s)(2.1e-3f * sr), depthB = (juno_s)(1.3e-3f * sr);
  juno_s baseA = c->baseA, baseB = c->baseB;
  const juno_s rateA = glide;
  const juno_s rateB = glide;
  juno_s lpL = c->lpL, lpR = c->lpR;
  const juno_s lpc = c->lpCoef;
  const int size = c->size;
  float *bufA = c->bufA, *bufB = c->bufB;
  int w = c->w;                          /* LOCAL, published after the loop */

  for (i = 0; i < n; i++) {
    bufA[w] = mono[i];
    bufB[w] = mono[i];

    baseA += (tgtA - baseA) * rateA;
    baseB += (tgtB - baseB) * rateB;
    mixA  += (tgtMixA - mixA) * mixRate;
    mixB  += (tgtMixB - mixB) * mixRate;
    dryMix += (tgtDry - dryMix) * mixRate;

    /* Mode 0 with settled mix and a silent wet filter is a dry multiply.
     * tanh(0) is 0, so this matches the full path sample for sample, and
     * the delay lines and ramps still run so a later mode change crossfades. */
    if (mixA <= JUNO_SC(1e-4f) && mixB <= JUNO_SC(1e-4f)
        && lpL == JUNO_SC(0.0f) && lpR == JUNO_SC(0.0f)) {
      float dry = mono[i] * (float)dryMix;
      outL[i] = dry;
      outR[i] = dry;
    } else {
      juno_s wetL = JUNO_SC(0.0f), wetR = JUNO_SC(0.0f);
      if (mixA > JUNO_SC(1e-4f)) {
        juno_s mA = chorus_sin(dA);
        juno_s sA = baseA + depthA * mA;
        juno_s wA = mixA;
        wetL += (juno_s)chorus_read(bufA, size, w, sA) * wA;
        wetR += (juno_s)chorus_read(bufA, size, w, baseA + depthA * -mA) * wA;
      }
      if (mixB > JUNO_SC(1e-4f)) {
        juno_s mB = chorus_sin(dB);
        juno_s sB = baseB + depthB * mB;
        juno_s wB = mixB * JUNO_SC(0.75f);
        wetL += (juno_s)chorus_read(bufB, size, w, sB) * wB;
        wetR += (juno_s)chorus_read(bufB, size, w, baseB + depthB * -mB) * wB;
      }

      /* BBD band-limiting + gentle saturation */
      lpL += lpc * (wetL - lpL);
      lpR += lpc * (wetR - lpR);
      float tL = chorus_tanh((float)lpL * 1.2f) * 0.85f;
      float tR = chorus_tanh((float)lpR * 1.2f) * 0.85f;

      float dry = mono[i];
      outL[i] = dry * (float)dryMix + tL * 0.18f;
      outR[i] = dry * (float)dryMix + tR * 0.18f;
    }

    w++; if (w >= size) w = 0;
    dA += incA; if (dA >= JUNO_SC(1.0f)) dA -= JUNO_SC(1.0f);
    dB += incB; if (dB >= JUNO_SC(1.0f)) dB -= JUNO_SC(1.0f);
  }

  c->w = w;
  c->phaseA = dA;
  c->phaseB = dB;
  c->baseA = baseA;
  c->baseB = baseB;
  c->mixA = mixA;
  c->mixB = mixB;
  c->dryMix = dryMix;
  c->lpL = lpL;
  c->lpR = lpR;
}

void juno_chorus_process(JunoChorus *c, const float *mono, int n,
                         float *outL, float *outR) {
  const int mode = c->mode;
  const float sr = c->sr;
  /* No early-out for mode 0: everything crossfades through the same loop, so a
     mode change does not step the output gain. */
  const int useA = (mode == 1 || mode == 3);
  const int useB = (mode == 2 || mode == 3);
  const juno_s trim = (juno_s)((mode == 3) ? 0.71f : 1.0f);
  const juno_s tgtMixA = useA ? trim : JUNO_SC(0.0f);
  const juno_s tgtMixB = useB ? trim : JUNO_SC(0.0f);
  /*  exp stays here. A call from the RAM loop back to flash does not reach. */
  const juno_s mixRate = (juno_s)(1.0f - fm_expf(-1.0f / (6e-3f * sr)));   /* ~6 ms fade */
  const juno_s glide = (juno_s)(1.0f - fm_expf(-1.0f / (2.5e-3f * sr)));    /* ~2.5 ms */
  /*  Wet used to match the dry, both at 0.62. On a held note the moving
   *  delay then cancelled the tone and brought it back once each sweep.
   *  The dry note stays up. The wet is a quieter layer under it. */
  const juno_s tgtDry = (juno_s)((mode == 0) ? 1.0f : 0.88f);
#ifdef JULIE46_DEVICE
  if (c->halfMono && n >= 2 && (n % 2) == 0 && (n / 2) <= c->halfCap) {
    int i, h = n / 2;
    float dry;
    for (i = 0; i < h; i++)
      c->halfMono[i] = 0.5f * (mono[2 * i] + mono[2 * i + 1]);
    PLAT_FAR(chorus_run)(c, c->halfMono, h, c->halfL, c->halfR,
                         mixRate, glide, tgtDry, tgtMixA, tgtMixB);
    dry = (float)c->dryMix;
    if (mode == 0 && c->mixA <= JUNO_SC(1e-4f) && c->mixB <= JUNO_SC(1e-4f)) {
      for (i = 0; i < n; i++) {
        float y = mono[i] * dry;
        outL[i] = y;
        outR[i] = y;
      }
    } else {
      for (i = 0; i < h; i++) {
        float wetL = c->halfL[i] - c->halfMono[i] * dry;
        float wetR = c->halfR[i] - c->halfMono[i] * dry;
        outL[2 * i] = mono[2 * i] * dry + wetL;
        outR[2 * i] = mono[2 * i] * dry + wetR;
        outL[2 * i + 1] = mono[2 * i + 1] * dry + wetL;
        outR[2 * i + 1] = mono[2 * i + 1] * dry + wetR;
      }
    }
    return;
  }
  PLAT_FAR(chorus_run)(c, mono, n, outL, outR, mixRate, glide, tgtDry, tgtMixA, tgtMixB);
#else
  chorus_run(c, mono, n, outL, outR, mixRate, glide, tgtDry, tgtMixA, tgtMixB);
#endif
}
