# julie-46

Version 0.0.0. This is the base. Later work on this tree is a bugfix.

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

### Bluetooth MIDI

The FM-1 is a BLE-MIDI device to a computer or tablet and, as the central,
connects to one BLE-MIDI master keyboard (Korg microKEY Air, Akai LPK25
Wireless, an MD-BT01 on a keyboard's DIN out, and the like). It runs on
fm1-base's own stack (`bt/`), so no JieLi library is linked and the licence
stays MPL-2.0. The keyboard's notes, CCs, pitch bend and program changes
arrive on the same route as USB's, so a track's MIDI channel (1-16) picks
the track exactly as with a cable. The panel keys go out over Bluetooth as
well as over USB.

The controls are a fifth GLO page, `BLE` (5/5; GLO, then ALGO to step
there):

| Knob | Control | Shows |
| --- | --- | --- |
| K1 | Bluetooth on or off | `ON` / `OFF` |
| K2 | Device: walks what the scan found | the device's name |
| K3 | Link: connect the pick, or let it go | `connect` / `let go` |
| K4 | Status | `IDLE`, `LINKING`, `CONNECTED`, `USB DEV`, `OFF` |

The scan runs only while that page is up and nothing is connected. A device
that connects, gives up or is lost is said on the message line (`BLE
CONNECTED`, `BLE DEVICE LOST`, `BLE NO ANSWER`). K1's setting is kept in the
flash (`OBJ_BLESET`) and read again at power-on: the radio is quiet while it
is `OFF`. As a BLE-MIDI device to a computer or tablet the FM-1 pairs
(`ble_pairing`), with the bond kept in `OBJ_BLE`; a device that asks for a
passkey gets a six-digit code on the message line (`BLE CODE 123456`). The
keyboard link itself does not pair or encrypt (`ble_central = 3`): that is
what a BLE-MIDI keyboard needs, and the encrypted link's software AES-CCM in
the BLE interrupt reset the unit once. A keyboard that insists on an
encrypted link is refused by this build.

The radio costs 57552 bytes of image and 11488 bytes of RAM (`.data`+`.bss`
goes from 32444 to 43988); flash is 207268 bytes of the 581564-byte app slot.
Those figures include the watchdog probe below (about 1.4 KB).
The keyboard link is level 3 (`ble_central = 3`): the FM-1 connects as the
central with no pairing or link encryption of its own, because the encrypted
link put a software AES-CCM decrypt in the BLE interrupt and one of those
interrupts ran 319 ms on the FM-1 (`isr_max_us` in the radio log), which
reset the unit. The link keeps 27-octet PDUs (`BLE_LL_MAX_OCTETS 27`, no
data length extension, as M-VAVE's firmware runs it) and a 23-octet ATT MTU.
The FM-1 as a BLE-MIDI device to a computer still pairs (`ble_pairing`).
The 261120-byte engine heap in the pool is unchanged; the own stack keeps
its own buffers in RAM, and the pool has 8700 bytes spare.

### The watchdog probe

A watchdog reset writes no crash record on fm1-base (`fm1_crash` stays
invalid, and so no debug-stats snapshot either). What it leaves is the radio
log (`F0 7D 4C 47`), whose `wdt_stage` says only which main-loop step the
watchdog found. The app adds one readout of its own, in `.noinit` so it
survives the reset (`app/probe.c`):

    F0 7D 4C 50 F7   ->  resets N isrmaxmsgs K isrmaxus U framemaxus F
                         inputmaxus I savemaxus S saves SN redrawmaxus D
                         redraws DN renders RN msgs MN upms B
    F0 7D 4C 50 43 4C 52 F7  clear

`isrmaxmsgs` is the most MIDI messages one audio interrupt dispatched
(`app_render` drains the input queue, so a burst is work inside the
interrupt), `isrmaxus` the longest `app_render`, `framemaxus` the longest
`app_frame`, `inputmaxus` the longest `input()` pass, `savemaxus` the longest
`master_save()` (a flash write) and `redrawmaxus` the longest `draw()`.
`resets` counts boots that found a record already: a watchdog reset, as
opposed to a power-on. It costs a few loads per block, a few reads a frame and
nothing in the flash.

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
`69ef1b9bcb01c8e5a01ff3284486b3b2fe10411862cd245ee1a6638cda66930a`.
The image is 207268 bytes. RAM `.data` plus `.bss` is 43988 of 98304
bytes. The pool is 335364 of 344064 bytes. A dev build is not signed.
`just firmware` writes that package to the FM-1 on the cable. A signed
release comes from the tag, built on GitHub
(`.github/workflows/release.yml`).

```sh
just check     # app, voices, shared room, 500 ms delay, chorus, frozen FX
just clip      # single-track clipping gestures
just headroom  # stereo overload diagnostics, including both strips
just host      # out/demo.wav
just rec       # out/selftest-host.wav, the host reverb take
just firmware  # build app/build/julie-46.fwsc and install it on the FM-1
just web       # the preview in the browser, with the installer in it
just install   # the same: `just web` (the install is the preview's panel)
```

## A local clone

What a checkout needs, and what each piece is for:

| | needed for |
| --- | --- |
| `just` | every recipe in this README |
| `zig` | `just web` / `just install`: the preview is WebAssembly, built with `zig cc -target wasm32-wasi`. **No Emscripten.** Not needed by `just check`, `host`, `clip`, `headroom` or `rec` |
| fm1-base | as `../fm1-base`, or `base/` (the CI layout), at the commit `app/PIN` names (`felucca-bsp` at its line, as a submodule). Every recipe reads it: `just check` for `fastmath.h` and `plat.h`, `just web` for its emulator page and installer, `just firmware` for its `build.py` and `fm1_install.py` |
| `cc`, `python3` | `just check`, `host`, `clip`, `headroom`, `rec`; every tool here is Python. `just firmware` also needs the FM-1 on USB-MIDI |
| Pillow | the font generator `just web` runs (`fm1-base/tools/gen_font.py`) |
| the JieLi toolchain | `just firmware`, and `just web`'s package build. `fm1-base/tools/setup_toolchain.sh` pins one in `fm1-base/.toolchain/` (or set `JIELI_TOOLCHAIN`). Without it `just web` still builds the preview and keeps the last package in `app/build/*.fwsc` |

Nothing needs `m-flasher`. Its own work — download mode, a full flash backup and
restore, the bootloader — is not on any recipe here, and not on the install page
either.

```sh
git clone --recursive https://github.com/charlesvestal/fm1-base  # beside this tree
git clone https://github.com/j-o-r/julie-46
# fm1-base at the pinned commit, its felucca-bsp submodule with it:
git -C fm1-base checkout "$(awk '$1 == "fm1-base" {print $2}' julie-46/app/PIN)"
git -C fm1-base submodule update --init bsp
```

## The preview, and installing from it

`just web` builds the browser preview with zig (`web/build.py`) and serves it on
http://localhost:8767 (`web/serve.py`). It is the two-track engine, not the
general one; Emscripten is not needed and fm1-base is read, not changed.

The same run builds the FM-1 package from the same sources and puts fm1-base's
installer beside the page (`web/install.py`, the page the site publishes at
/install/). Both carry one build id: fm1-base's `build_id()`, a hash of this
tree's `app/`, fm1-base's `device/` and `include/`, and felucca-bsp's `chip/`.
The preview is linked with it (`-DFM1B_BUILD`) and the device build prints it; the
two are compared and `just web` stops if they disagree. What you hear in the
preview and what the panel can write are therefore the same sources, by
construction and by check, not by habit.

The preview page carries an **Install on an FM-1** panel and `just install` is
that panel: the installer in a frame, for this tree's package. Test a build in
the preview, press Install, and it is written over USB-MIDI to an FM-1 on the
cable. Chrome or Edge; the browser asks once to allow MIDI.

The preview's audio pauses while a write runs. fm1-base's update loader shows
`USB LOST / RECONNECT THE CABLE` and stops taking the write once the host has
been silent for 2 s (`bsp/loader/ldr_screen.c`), and a 44 kHz worklet plus its
30 fps screen redraw on the same thread as the installer is what makes a slow
answer slow enough. The installer page flags its own `writing` on its document
element; the preview watches that and suspends its AudioContext, so the
emulator is not stepped at all until the write is done. That screen message is
a display state, not a failure: the loader keeps retrying for 5 s, and pressing
Install again resumes (replugging the cable alone sends nothing — the host has
to send the upgrade command).

`app/` follows the shape of a small FM-1 app: board, synth, MIDI,
screen, and the Q23 output mix. The board for the chip is fm1-base,
not vendored here. `app/board/device.h` is the call the audio half
makes.
