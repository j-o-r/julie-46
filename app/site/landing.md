# julie-46

Two DCO tracks for the M-VAVE FM-1, in the shape of a late-1980s Juno:
each track its own four-note synth on its own MIDI channel, and one shared
room over both.

## Install

[The installer](install/) writes {{PKG}} (version {{VERSION}}) over USB-MIDI
from Chrome or Edge, after checking it against the package's identity and
SHA-256. Nothing is uploaded: the page and the file are this repository's.
It needs Web MIDI, so Chrome or Edge; Firefox and Safari cannot install.

Install from the official V15, or from another custom firmware. Before you
switch, back up whatever the firmware you are on has saved: another
firmware may not read it, and coming back does not always bring it back.

## What it plays

Tracks 1 and 2 are independent synths; each plays four notes, and the
engine keeps six voice slots, so a unison stack still fits. Each track is a
DCO: saw, sine, pulse, sub and noise, filter, and envelope, with chorus and
an independent 30-500 ms delay. Home shows both rows; the encoder moves the
selection and stops at the ends. Each track has its own MIDI channel, 1-16,
starting on 1 and 2.

EDIT opens the focused track: enable, MIDI channel, strip level, then the
voice. SELECT steps a page, ALGO steps a group, and K1-K4 move the four
controls on that page. GLO opens the master bus: ceiling, trim, tape,
compressor and the shared reverb. Those values, the slots and the keyboard's
octave shift stay in the device's flash and come back at startup.

PRESET opens the 128 slots; SAVE names the voice and stores it. Slots 0 to 4
start as bass, warm pad, plucked, vince's lead and fantasy BD.

## What is in the package

The firmware is `{{PKG}}`, identity `FM-1_4600` in a development build and
`FM-1_46XXYYZZ` in a release. The package carries Felucca's update loader,
so the FM-1 can always be updated again from any other firmware.

Source, licensing and how to build it: [the repository](https://github.com/j-o-r/julie-46).
