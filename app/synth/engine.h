/* The engine slot. The DSP is dsp/engine, built for two DCO tracks.
 * The FM-1 RAM-code window is 32 KB and the sample loop calls the rest
 * of the engine, so the render stays in flash and runs through the cache. */
#ifndef JULIE46_ENGINE_H
#define JULIE46_ENGINE_H

#ifndef APP_SR
#define APP_SR 44100
#endif
#ifndef APP_BLOCK
#define APP_BLOCK 128
#endif
#define APP_SYNTH_TRACKS 2
#define APP_DELAY_MAX_S 0.50f

#define APP_DSP_CODE

#endif
