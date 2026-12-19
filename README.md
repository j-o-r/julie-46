# julie-46

Version 0.0.0. This is the base. Later work on this tree is a bugfix.

; firmware flasher: `m-flasher`

Two DCO tracks for the M-VAVE FM-1. The sound is the engine in
`dsp/engine`, a copy of [julie-dsp](../julie-dsp) specialized for this
box and compiled only here. The sibling tree is left as it is.

- **Install:** [j-o-r.github.io/julie-46/install](https://j-o-r.github.io/julie-46/install/) — over USB-MIDI, in Chrome or Edge
- **Site:** [j-o-r.github.io/julie-46](https://j-o-r.github.io/julie-46/)
- **Releases:** [github.com/j-o-r/julie-46/releases](https://github.com/j-o-r/julie-46/releases) — the `.fwsc`, built and signed on GitHub from each tag

Tracks 1 and 2 are independent synths. Each one plays four notes. The
engine keeps six voice slots, so a unison stack still fits, and a fifth
key steals the oldest note. Each track is a DCO: saw, sine, pulse, sub,
noise, filter, and envelope, with chorus and an independent 30–500 ms delay.
Home shows both rows. The encoder moves the selection
and stops at the ends. A track can be on or off, and each has its own
MIDI channel, 1–16. They start on channels 1 and 2. Channel 10 is an
ordinary unused channel. The panel keys stay the pitched keyboard.
EDIT opens that track: enable, MIDI channel, strip level, then the
voice in the julie-166 groups. FX holds Chorus and Rev Send.
SELECT steps a page, ALGO steps a group, and K1–K4 move the four
controls on that page. While a track is in edit, ENV, LFO, and
FX open those groups. GLO opens the master bus: ceiling, trim, tape,
compressor and shared reverb. Those values are
kept in the device settings and read again at startup. OCT− and OCT+
shift the keyboard by an octave, from −2 to +2, and that shift is
kept too. A CC on a track's channel sets that control on every strip
using the channel. Pitch bend is ±2 semitones.

The header of each screen shows the focused track, its patch slot, and
the patch name. The screen follows a late-1980s Ensoniq panel: a rule under
the header and above the key hints, the focused track in a ruled band with its
number and slot boxed, and each editable value in a box whose edge says it can
be turned. The highlight is green (`APP_PALETTE 0` in `app/app.h`, which is
also the splash colour); rules and labels are neutral grey, so colour only ever
marks something you can turn. These are drawn marks, not a new layout: every page keeps its lines,
its order and its key hints. A star follows the name once that voice has been
edited. Home shows the same slot and name on each track. PRESET opens
the slot list for the focused track. SELECT moves through 0–127, and
SEL loads that slot. SAVE names the voice and stores it in a slot.
SELECT picks the destination, ALGO walks the character, K3 moves along
the name, and K4 deletes. SAVE again writes it and clears the star.
The device keeps the slots and reads them again at startup, and each
track comes back on the slot it was using. A program change loads the
slot into the first synth on that channel and leaves that track's MIDI
channel as it was. Slots 0 to 4 start as bass, warm pad, plucked,
vince's lead, and fantasy BD. Saving over one keeps that version.
A free slot loads the init voice and stays free. On
the host the same slots are the julie-166 text files `0.patch` …
`127.patch`.

On DELAY (11/13), K1–K4 set Delay, Time, Feedback and Tone (CC 94–97).
K2 sweeps exponentially from 30.0 to 500.0 ms. Each track has its own
mono delay before the chorus. There is no tempo or sync control. Patches
store the knob position, not milliseconds: the init setting now maps to
80.3 ms and vince's lead to 97.8 ms. Older patches use the new curve too.

### Shared reverb

On each track's FX page (10/13), K1 sets Chorus (CC 91) and K2 sets
Rev Send (CC 92). The send is saved with the patch. Set it to zero to keep
that track dry, even when the other track is enabled at full send. Each
send follows its own pan and level and includes delay echoes but not the
chorus sweep. At full send, that track keeps 25% direct signal. Disabling
a track stops new input to the room without cutting off existing tails.

Press GLO, then ALGO to jump to REVERB (4/4), or use SELECT to step there.
The four controls are global and panel-only. CC 93 is unassigned.

| Knob | Control | Range | Default |
| --- | --- | --- | --- |
| K1 | Decay | 0.30–4.00 s nominal | 1.10 s |
| K2 | Damp | 0–100, higher is darker | 50 |
| K3 | Low Cut | 20–500 Hz on the return | 100 Hz |
| K4 | Return | 0–100, reflections only | 75 |

Return zero mutes the reflections without changing either send's direct
gain. Turn the send down for full dry level. Send and room edits use a
20 ms time constant. With Damp 50 and Low Cut 100 Hz, the measured stereo
wet energy fell 60 dB in approximately 0.37, 1.16 and 4.04 s at minimum,
middle and maximum Decay. The displayed times are targets, not silence
deadlines. The hall uses eight feedback lines and three diffusers on each
input. The read points move slowly and independently (±0.415 ms) to break
up fixed resonances. This motion affects only the reflections. Above about
2 s Decay, the room reduces new input to limit buildup without turning
down the dry signal or master. The 0.30–4.00 s knob mapping is unchanged.

Changing a patch never changes the room. The device stores the room with
the other master settings, octave and two patch slots. Older settings
records keep their previous values and use the new room defaults.
Tape, compressor, ceiling and trim follow the dry and room sum.

### Build and memory

At 44100 Hz each delay uses 22058 floats, including eight guard samples.
Each chorus has two independent 512-sample lines for taps up to 6.1 ms.
Loud chords and unison can still overload the bus. The device
heap is a 261120-byte block in the pool. The init allocation trace with
device sizes and alignment estimates 252400 bytes used, 8720 free.

The engine is float on the host and on the device: sample state,
coefficients, glide and pitch. Both call the board fastmath, with no
fused multiply-add, and the device compiles that same source. The
image reports no soft-double. This tree's package is
`app/build/julie-46.fwsc`, identity `FM-1_4600`, SHA-256
`53ac02a7ab413e54e88cfa2b2073cfa79ecfbbb4acbda700f04aed38ebc41767`.
The image is 142856 bytes. RAM `.data` plus `.bss` is 32444 of 98304
bytes. The pool is 335364 of 344064 bytes. A dev build is not signed and
is not installed from this tree: a release comes from the tag, built on
GitHub (`.github/workflows/release.yml`).

```sh
just check     # app, voices, shared room, 500 ms delay, chorus, frozen FX
just clip      # single-track clipping gestures
just headroom  # stereo overload diagnostics, including both strips
just host      # out/demo.wav
just rec       # out/selftest-host.wav, the host reverb take
just firmware  # app/build/julie-46.fwsc, not installed
```

`just web` stops. This tree has no browser preview.

`app/` follows the shape of a small FM-1 app: board, synth, MIDI,
screen, and the Q23 output mix. The board for the chip is fm1-base,
not vendored here. `app/board/device.h` is the call the audio half
makes.
