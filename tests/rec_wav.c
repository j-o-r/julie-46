/*  Host copy of the REC test. Writes a 16-bit stereo wav the same way the
 *  USB recording takes the device: the render's 24-bit samples, rounded
 *  down to 16. With a second file, slides the host take across it and
 *  reports how far the two differ once they are lined up. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_output.h"
#include "instrument.h"
#include "selftest.h"

static int16_t to_s16(int32_t v) {
    v = (v + 128) >> 8;
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;
    return (int16_t)v;
}

static int write_wav(const char *path, const int16_t *pcm, int frames) {
    FILE *f;
    uint32_t data = (uint32_t)frames * 4u;
    uint32_t riff = 36u + data;
    uint16_t ch = 2, bits = 16, blk = 4;
    uint32_t rate = 44100, bytes = rate * 4u;
    unsigned char h[44];
    size_t wr;
    f = fopen(path, "wb");
    if (!f) return -1;
    memcpy(h, "RIFF", 4);
    memcpy(h + 8, "WAVE", 4);
    memcpy(h + 12, "fmt ", 4);
    h[4] = (unsigned char)riff; h[5] = (unsigned char)(riff >> 8);
    h[6] = (unsigned char)(riff >> 16); h[7] = (unsigned char)(riff >> 24);
    h[16] = 16; h[17] = 0; h[18] = 0; h[19] = 0;
    h[20] = 1; h[21] = 0;
    h[22] = (unsigned char)ch; h[23] = 0;
    h[24] = (unsigned char)rate; h[25] = (unsigned char)(rate >> 8);
    h[26] = (unsigned char)(rate >> 16); h[27] = (unsigned char)(rate >> 24);
    h[28] = (unsigned char)bytes; h[29] = (unsigned char)(bytes >> 8);
    h[30] = (unsigned char)(bytes >> 16); h[31] = (unsigned char)(bytes >> 24);
    h[32] = (unsigned char)blk; h[33] = (unsigned char)(blk >> 8);
    h[34] = (unsigned char)bits; h[35] = 0;
    memcpy(h + 36, "data", 4);
    h[40] = (unsigned char)data; h[41] = (unsigned char)(data >> 8);
    h[42] = (unsigned char)(data >> 16); h[43] = (unsigned char)(data >> 24);
    if (fwrite(h, 1, 44, f) != 44) { fclose(f); return -1; }
    wr = fwrite(pcm, sizeof(int16_t), (size_t)frames * 2u, f);
    fclose(f);
    return wr == (size_t)frames * 2u ? 0 : -1;
}

/*  data chunk of a 16-bit stereo 44100 wav. *n is frames. */
static int16_t *read_wav(const char *path, int *n) {
    FILE *f;
    unsigned char b[12];
    int16_t *pcm = NULL;
    f = fopen(path, "rb");
    if (!f) return NULL;
    if (fread(b, 1, 12, f) != 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) {
        fclose(f);
        return NULL;
    }
    for (;;) {
        unsigned char c[8];
        uint32_t sz, rate;
        uint16_t fmt, ch, bits;
        if (fread(c, 1, 8, f) != 8) break;
        sz = (uint32_t)c[4] | ((uint32_t)c[5] << 8) | ((uint32_t)c[6] << 16) | ((uint32_t)c[7] << 24);
        if (memcmp(c, "fmt ", 4) == 0) {
            unsigned char fm[16];
            if (sz < 16 || fread(fm, 1, 16, f) != 16) break;
            if (sz > 16) fseek(f, (long)(sz - 16), SEEK_CUR);
            fmt = (uint16_t)(fm[0] | (fm[1] << 8));
            ch = (uint16_t)(fm[2] | (fm[3] << 8));
            rate = (uint32_t)fm[4] | ((uint32_t)fm[5] << 8) | ((uint32_t)fm[6] << 16) | ((uint32_t)fm[7] << 24);
            bits = (uint16_t)(fm[14] | (fm[15] << 8));
            if (fmt != 1 || ch != 2 || rate != 44100 || bits != 16) {
                fprintf(stderr, "%s is not 16-bit stereo 44100\n", path);
                fclose(f);
                return NULL;
            }
        } else if (memcmp(c, "data", 4) == 0) {
            pcm = (int16_t *)malloc(sz);
            if (!pcm || fread(pcm, 1, sz, f) != sz) {
                free(pcm);
                pcm = NULL;
            }
            *n = (int)(sz / 4u);
            break;
        } else {
            fseek(f, (long)sz, SEEK_CUR);
        }
    }
    fclose(f);
    return pcm;
}

static void compare(const int16_t *host, int hn, const char *path) {
    int dn = 0, lag, best, step, i, a, b;
    int16_t *dev;
    double bestc, err, href, dref;
    dev = read_wav(path, &dn);
    if (!dev) {
        fprintf(stderr, "could not read %s\n", path);
        return;
    }
    if (dn < hn) {
        fprintf(stderr, "device file is shorter than the test (%d < %d frames)\n", dn, hn);
        free(dev);
        return;
    }
    /*  Coarse slide on the first second, then a tight pass around the peak. */
    best = 0;
    bestc = -1.0e300;
    step = 32;
    for (lag = 0; lag + hn <= dn; lag += step) {
        double c = 0.0;
        int n = 44100;
        if (n > hn) n = hn;
        for (i = 0; i < n; i += 8) {
            int k = (lag + i) * 2;
            c += (double)host[i * 2] * (double)dev[k];
        }
        if (c > bestc) { bestc = c; best = lag; }
    }
    a = best - step;
    b = best + step;
    if (a < 0) a = 0;
    if (b + hn > dn) b = dn - hn;
    for (lag = a; lag <= b; lag++) {
        double c = 0.0;
        int n = 44100;
        if (n > hn) n = hn;
        for (i = 0; i < n; i += 4) {
            int k = (lag + i) * 2;
            c += (double)host[i * 2] * (double)dev[k];
        }
        if (c > bestc) { bestc = c; best = lag; }
    }
    err = 0.0;
    href = 0.0;
    dref = 0.0;
    for (i = 0; i < hn; i++) {
        double h = (double)host[i * 2];
        double d = (double)dev[(best + i) * 2];
        double e = d - h;
        err += e * e;
        href += h * h;
        dref += d * d;
    }
    printf("lined up %d samples (%.1f ms) into %s\n", best, 1000.0 * best / 44100.0, path);
    printf("difference %.1f%% of the host  (device rms / host rms %.2f)\n",
           href > 0.0 ? 100.0 * sqrt(err / href) : 0.0,
           href > 0.0 ? sqrt(dref / href) : 0.0);
    free(dev);
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "out/selftest-host.wav";
    int32_t q[128 * 2];
    int16_t *pcm;
    int cap = 44100 * 20, n = 0;
    if (instrument_init() != 0) return 1;
    pcm = (int16_t *)malloc(sizeof(int16_t) * (size_t)cap * 2u);
    if (!pcm) return 1;
    audio_output_set_gain(0.25f);
    selftest_begin();
    while (selftest_busy()) {
        int k;
        if (n + 128 > cap) break;
        selftest_before(128);
        instrument_render(q, 128);
        selftest_after();
        for (k = 0; k < 128 * 2; k++) pcm[(n * 2) + k] = to_s16(q[k]);
        n += 128;
    }
    if (write_wav(path, pcm, n) != 0) {
        fprintf(stderr, "could not write %s\n", path);
        return 1;
    }
    printf("host %s  %d frames  %.2f s\n", path, n, (double)n / 44100.0);
    printf("reverb off, then reverb 100 / decay 100, F3 sixteenths, gain 0.25\n");
    if (argc > 2 && argv[2][0]) compare(pcm, n, argv[2]);
    free(pcm);
    instrument_shutdown();
    return 0;
}
