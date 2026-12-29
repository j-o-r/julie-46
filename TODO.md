# TODO — julie-46

Open issues only. Everything already fixed (BLE bring-up, the `debug_stats`
watchdog, the sequencer test harness, the USB/MIDI `input()` stall) is gone
from this file; the history is in the git log and in the README.

State of the tree this file describes: `just check` = 74 passed, 0 failed;
firmware 207268 B of the 581564 B app slot, RAM `.data+.bss` 43988 of 98304,
pool 335364 of 344064. `just firmware` builds `app/build/julie-46.fwsc` and
installs that package on the FM-1.

The USB stall was eight held voices with chorus and reverb overrunning the
2.90 ms audio block, which starved `input()` until the watchdog fired. Device
voice, mixer, chorus and reverb now run from RAM, chorus and reverb run at
half rate, and the CPU is at 396 MHz. The filter stays at 1x until resonance
and cutoff would ring at Nyquist, then that voice runs at 2x. Always-on 1x
made the factory plucked voice buzz; always-on 2x missed the block with
eight voices and all FX.

---

## 1. `midi_in_overflow` latches: after one burst, no MIDI in ever again

`bsp/chip/usb.c` (fm1-base, not this tree):

```c
if (midi_in_overflow) return 0;              /* latched, never cleared */
if (mi_w - mi_r >= MQ) { midi_in_overflow = 1; return 0; }
```

`MQ` is 64 packets. When the 64-slot input ring fills once (a burst faster
than the audio interrupt drains it), every later message is dropped until a
power cycle. That matches "the MIDI stopped working" independent of any reset.

USB `ep1_take` NAKs when the ring has fewer than 24 free slots, so USB alone
should not overflow. BLE can still fill the same ring.

It is third-party code: report it upstream (fm1-base / felucca-bsp) or patch
it locally with a clear-on-drain. Not patched here yet.

---

## 2. Polyphony and voice stealing — review the behaviour after MIDI arrives

Requested for review: what the synth does *after* the note is received.
Nothing here has been changed; this is the question list.

Facts as they stand (`dsp/engine/juno.h`, `juno_engine.c`, `app/edit.c`):

- `JUNO_MAX_VOICES 6` voice slots per track, `JUNO_MAX_NOTES 4` notes at once.
- `juno_polyphony_notes(v)` = `1 + (int)(v*5 + 0.5)`, then capped at
  `JUNO_MAX_NOTES` (4). So the `Poly` knob (PERF page, `app/edit.c`) maps
  0.0→1, 0.1→2, 0.3→3, 0.5→4, and **0.6…1.0 all collapse to 4** — the top half
  of the knob does nothing. Default is 1.0 → 4 notes.
- Measured on the host (a small C program against `juno_abi_*`): with `poly` at 4 and five held keys
  `60 62 64 65 67`, the pool ends up `67 62 64 65` — **60 is gone**, i.e. the
  oldest held note is the one stolen, and only 4 of the 6 slots are used.
- Measured: with `unison` at 3, one key takes 3 voices (slots 0..2) and a
  second key **replaces** the first — 60 → 0 voices, 64 → 3 voices. Unison is
  strictly one note at a time.
- `JUNO_UNISON` stacks voices (2..6) for one key: `unison = n` means
  `(int)value + 1`, so 1 → off, 2 → two voices … 5 → six.
- With `useUnison` true, `juno_engine_note_on` sets `first = 0` and never
  calls `pick_voice` — the stack always occupies slots 0..count-1, and any
  voice of the *same* pitch outside that range is retired. A different
  pitch's stack is simply overwritten by the next note-on.
- `pick_voice()` allocates: same pitch already active → reuse it; else the
  first free slot in `bound`; else steal — **first a voice in
  `JUNO_ENV_RELEASE` (the oldest releasing), otherwise the oldest `serial`**
  (the oldest held note).
- `juno_voice_retire()` fades the stolen voice out over `REPLACE_SAMPLES` (128
  frames, 2.9 ms) rather than cutting it — that is the click-free steal.
- A fifth *held* key therefore steals the oldest held note. README says: "a
  fifth key steals the oldest note".
- Measured: with 60 62 64 65 held and 62 released (ringing), the next note-on
  (67) takes **62's slot** — the releasing voice goes first, the three held
  ones stay. So the steal order is: releasing (oldest) → oldest held.
- `juno_engine_promote_structural()` defers a `Poly` / `Unison` change while
  a key is held (it takes effect at the next note-on).
- There is a sustain-pedal field (`e->sustainPedal`, `e->sustained[128]`) in
  the engine, but `app/midi_router.c` never sets it: **CC 64 does nothing**.
  Worth deciding whether it should.
- Every key-down still has to be processed: the panel scans low to high, and
  a smash of many keys cannot be filtered to the lowest notes beforehand.
  Ten notes on one track leave the last four by arrival order.

Questions to answer (decide, then write it in the README and cover it in
`tests/voice_pool_test.c`, which already inspects all six slots):

1. Is "steal oldest held" the behaviour we want, or should a releasing voice
   always win over a held one (it does), and then oldest-held by *note-on
   time* (it does)? Any preference for stealing the *quietest* or the
   *newest*? (The comment in `pick_voice` argues against quietest.)
2. Should the `Poly` knob be allowed to reach 6 (all slots) instead of
   capping at 4? The cap is the reason 0.6–1.0 is dead knob travel.
3. Unison + polyphony interaction: with `unison = 3` and `poly = 4`, should
   more than one note be possible at all? Today unison is one note at a time
   (`first = 0`, `pick_voice` unused while `useUnison`), so `poly` does nothing
   while a stack is on, and a second key replaces the first. Decide whether
   that is the intent (many Juno-style unison modes are monophonic) or whether
   the stack should sit inside a multi-note pool.
4. Sustain pedal: implement CC 64 (the engine already has the plumbing), or
   remove the dead field.
5. Should a stolen voice's release tail count against the voice pool? (Today
   `active` covers the tail, so a note that is only releasing can be stolen
   first — check that this cannot starve a held note.)
6. Add tests pinning whichever answers are chosen, in
   `tests/voice_pool_test.c` (it already checks `polyphony`,
   `polyphonyWanted`, slot counts and the 128-frame retire fade).

---

## 3. BLE MIDI (reduced: level 3, no link encryption)

The BLE path works (GLO → `BLE` page 5/5: K1 on/off, K2 device, K3 connect,
K4 status; the radio log and `F0 7D 4C 44 …` remote confirm the scan). Two
things to keep in mind:

- The keyboard link is **level 3** (`ble_central = 3`): the FM-1 does not pair
  or encrypt towards the keyboard. That was chosen because the *encrypted*
  link put a software AES-CCM decrypt inside the BLE interrupt (one interrupt
  at 319 ms on the FM-1, then watchdog resets). A keyboard that insists on an
  encrypted link will be refused (`NEEDS PAIRING` on the page). Revisit only
  with a measurement of the real ISR cost, not by flipping the option back.
- `BLE_LL_MAX_OCTETS 27u` and `BLE_ATT_MTU_MAX 23u` are set in `app/app.h`
  (no data length extension, 23-octet ATT MTU) — same reason. If BLE MIDI
  throughput matters later, measure before raising them.

Still open:

- Playing a digital piano over BLE MIDI crashed the unit. USB holds no longer
  stall `input()`, but the BLE piano path has not been remeasured on that
  firmware.
- Not verified on hardware: the BLE keyboard link end to end (the scan and the
  page are confirmed, the actual keyboard connection is not).

---

## 4. Eight open resonant voices with all FX can still miss the block

The factory plucked patch now plays clean, and held 4+4 plucked chords with
chorus, reverb and delay stay under the 2.90 ms block (`isrlastus` 2784 µs,
probe 13 ms). The warm pad at its own resonance also stays under budget
with all FX (`isrlastus` 2850 µs). Raising that pad to resonance 80 and
cutoff 100 forces every voice to 2x; eight of those voices with all FX
then hit `isrlastus` 2978 µs and `input()` waited more than a second.
USB stayed `1209:0001` and the unit did not reset. A cheaper 2x path, or
a cap on how many voices run at 2x, is still open.

---

## 5. Housekeeping

- `app/probe.c` is a diagnostic that ships in the release image (about 1.4 KB).
  Decide whether it stays (it costs nothing at runtime and is the only
  readout that survives a watchdog reset) or moves behind a define.
- The documented probe clear `F0 7D 4C 50 43 4C 52 F7` does nothing: the
  handler wants `n >= 7` payload bytes after `F0`, and that frame has 6.
  A padded clear replies `cleared`, then freezes new samples until reboot.
- `app/fm1.toml` has `debug_stats` / `crash_history` commented out on
  purpose: with them on, the stats code in the main loop tripped the watchdog
  under load (stage "the debug stats"), and a watchdog reset writes neither a
  crash record nor a stats snapshot on fm1-base, so they bought nothing here.
- `web/build.py` was changed to pass `FM1B_BLE_CENTRAL=1` so the browser
  preview matches the device build. Keep the two in step.
