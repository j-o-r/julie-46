/* juno_state.h — the savable state: one patch per sound, one global master.
 *
 * WHY THIS IS NOT IN juno_params.h
 * --------------------------------
 * juno_params.h is the PATCH: 42 numbers, index-addressed, mirrored into the JS
 * reference so the goldens can be rendered from it. Everything in it must be
 * reproducible by the oracle, and that is why it holds no mixer fields, no
 * master bus and no sample source -- the reference has none of those things.
 *
 * But a saved project has to remember them. This header is the second half: the
 * fields that are NOT in the parameter table, split the way the signal path
 * splits them.
 *
 *   JUNO_PATCH_*   per SOUND. One set per strip, saved with the sound.
 *   JUNO_MASTER_*  global. Exactly ONE set, saved with the project.
 *
 * NOTHING HERE IS GOLDEN-VERIFIABLE. There is no reference implementation of a
 * master bus or of a mixer, so these are proved by properties in
 * tools/mixer_test.c, not by comparison. The parameter table is the opposite,
 * and that asymmetry is the whole reason the two lists are separate files.
 *
 * INDICES ARE APPEND-ONLY, exactly like juno_params.h, for the same reason: a
 * saved file addresses these by index-or-name, and a reorder silently moves
 * every saved sound. Append; never insert.
 *
 * WHAT IS DELIBERATELY NOT HERE
 * -----------------------------
 * The player, not the patch: modWheel, bend (juno_abi.h already says so),
 * sustain, and which notes are down. A patch that stored the mod wheel would
 * recall a sound at the wheel position it was saved at.
 * The sample rate: every coefficient derives from it (mixer.c hz_coef /
 * time_coef), so a patch is portable between 44.1 and 48 kHz by construction.
 * The effects' internal state: delay lines, reverb tank, detector envelope.
 * Panic clears those; a patch does not carry them.
 */
#ifndef JUNO_STATE_H
#define JUNO_STATE_H

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------- */
/*  Per sound: the fields a strip has that are not in the parameter table     */
/* ------------------------------------------------------------------------- */

enum {
  JUNO_PATCH_LEVEL = 0,   /* 0..1 linear                                             */
  JUNO_PATCH_PAN,         /* -1..1, equal power                                      */
  JUNO_PATCH_ENABLED,     /* 0/1: a disabled strip renders silence and takes no MIDI  */
  JUNO_PATCH_MIDI_CHANNEL,/* 1..16 (0 is clamped to 1: a strip on channel 0 is a bug) */
  JUNO_PATCH_SOUND,       /* persistent name; values are JUNO_ABI_SOURCE_*      */
  JUNO_PATCH_ROOT_NOTE,   /* the MIDI note the bound sample was recorded at          */
  /*  NO POLYPHONY HERE. It was added to this table first and then moved out:
   *  polyphony is a synth parameter -- a player turns it, a CC should reach it,
   *  and the browser page must show it -- so it belongs in juno_params.h at
   *  index 24, where soloVoice used to be. A field that is in BOTH tables would
   *  be two sources of truth for one number, and they would disagree the first
   *  time a loader set only one of them.                                    */
  JUNO_PATCH_NFIELDS
};

/*  Defaults, the ones mixer_init() and juno_abi_init() actually establish.
 *  midiChannel is 0 here because "strip N is on channel N+1" is a property of
 *  the strip's INDEX, not of the sound: a patch dropped onto another strip
 *  keeps that strip's channel. See juno_patch_default_for_strip().          */
static const float juno_patch_field_default[JUNO_PATCH_NFIELDS] = {
  1.0f,   /* level       */
  0.0f,   /* pan         */
  1.0f,   /* enabled     */
  0.0f,   /* midiChannel */
  0.0f,   /* sound/source: DCO */
  60.0f   /* rootNote    */
};

static const char *const juno_patch_field_name[JUNO_PATCH_NFIELDS] = {
  /*  "sound" is the persistent name of the source field. Do not rename it
   *  without a deliberate saved-format migration; its numeric values are now
   *  DCO/SAMPLE/STREAM, with STREAM unavailable until Phase 2.             */
  "level", "pan", "enabled", "midiChannel", "sound", "rootNote"
};

/*  MIDI channel N drives strip N, which is the device's rule (mixer.c). */
#define JUNO_PATCH_DEFAULT_CHANNEL(strip) ((float)((strip) + 1))

/* ------------------------------------------------------------------------- */
/*  Global: the master bus. ONE set, not one per strip                        */
/* ------------------------------------------------------------------------- */

enum {
  JUNO_MASTER_CEILING = 0,        /* hard limit, linear                             */
  JUNO_MASTER_OUT_GAIN,       /* trim after the ceiling; 1.0 = unity            */
  JUNO_MASTER_TAPE_AMOUNT,    /* the TARGET, not the ramp position              */
  JUNO_MASTER_TAPE_TONE,
  JUNO_MASTER_COMP_ON,
  JUNO_MASTER_COMP_THRESHOLD, /* linear 0..1                                    */
  JUNO_MASTER_COMP_RATIO,     /* 1..20                                          */
  JUNO_MASTER_COMP_ATTACK,    /* seconds                                        */
  JUNO_MASTER_COMP_RELEASE,   /* seconds                                        */
  JUNO_MASTER_COMP_MAKEUP,    /* linear                                         */
  JUNO_MASTER_COMP_KNEE,      /* dB, 0 = hard knee                              */
  JUNO_MASTER_REV_DECAY,     /* 0..1 mapped to nominal 0.30..4.00 s */
  JUNO_MASTER_REV_DAMP,      /* 0..1, brighter to darker */
  JUNO_MASTER_REV_LOW_CUT,   /* 0..1 mapped to 20..500 Hz */
  JUNO_MASTER_REV_RETURN,    /* 0..1, wet return only */
  JUNO_MASTER_NFIELDS
};

/*  The values mixer_init() establishes, and mixer_test.c asserts.
 *  ORDER: tape -> compressor -> limiter -> trim.                  */
static const float juno_master_field_default[JUNO_MASTER_NFIELDS] = {
  0.95f,   /* ceiling: the 106's own                                     */
  1.25f,   /* outGain: +1.9 dB, one voice near -12 dBFS, a chord under full scale */
  0.0f,    /* tape amount: bypassed, bit-exact                            */
  0.0f,    /* tape tone                                                   */
  0.0f,    /* comp: bypassed                                              */
  0.30f,   /* threshold: -10.5 dBFS                                       */
  4.0f,    /* ratio                                                       */
  0.010f,  /* attack: 10 ms                                               */
  0.150f,  /* release: 150 ms                                             */
  1.0f,    /* makeup                                                      */
  0.0f,    /* knee: hard */
  0.50f,   /* room decay: nominal 1.10 s */
  0.50f,   /* damp: 1800 Hz */
  0.50f,   /* low cut: 100 Hz */
  0.75f    /* room return */
};

static const char *const juno_master_field_name[JUNO_MASTER_NFIELDS] = {
  "ceiling", "outGain", "tapeAmount", "tapeTone",
  "compOn", "compThreshold", "compRatio", "compAttack", "compRelease",
  "compMakeup", "compKnee",
  "revDecay", "revDamp", "revLowCut", "revReturn"
};

#ifdef __cplusplus
}
#endif

#endif /* JUNO_STATE_H */
