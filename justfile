# julie-46 — two DCO tracks on the FM-1 shape.
# The DSP is dsp/engine, a copy specialized for this box.
# `just firmware` builds app/build/julie-46.fwsc with the pinned
# ../fm1-base and installs that package on the FM-1 over USB-MIDI.
# app/ is the app dir; the tree root is the repository, so firmware.json
# lands here too.
bak_glob := "*.bak*"
# fm1-base: base/ when the release workflow cloned it here as the CI layout, else the
# sibling ../fm1-base. `just firmware` and `just check` take either.
base := if path_exists('base/tools/build.py') == 'true' { 'base' } else { '../fm1-base' }
export CC := env('CC', 'cc')
export CFLAGS := env('CFLAGS', '-O2 -std=c11 -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -ffp-contract=off -I' + base + '/include -Iapp -Iapp/synth -Iapp/board -Idsp/engine')

dsp := "dsp/engine/*.c"
app := "app/audio_output.c app/instrument.c app/selftest.c app/midi_router.c app/edit.c app/ble.c app/probe.c app/screen.c app/patch.c app/synth/strip.c app/board/host.c"

default: check

check:
    @mkdir -p build
    {{CC}} {{CFLAGS}} tests/app_test.c {{app}} {{dsp}} -o build/app_test -lm
    ./build/app_test
    {{CC}} {{CFLAGS}} tests/p0_test.c {{dsp}} -o build/p0_test -lm
    ./build/p0_test
    {{CC}} {{CFLAGS}} tests/reverb_bus_test.c dsp/engine/juno_fx.c -o build/reverb_bus_test -lm
    ./build/reverb_bus_test
    {{CC}} {{CFLAGS}} tests/voice_transition_test.c {{dsp}} -o build/voice_transition_test -lm
    ./build/voice_transition_test
    {{CC}} {{CFLAGS}} tests/voice_pool_test.c {{dsp}} -o build/voice_pool_test -lm
    ./build/voice_pool_test
    {{CC}} {{CFLAGS}} tests/delay_test.c {{app}} {{dsp}} -o build/delay_test -lm
    ./build/delay_test
    {{CC}} {{CFLAGS}} tests/reverb_test.c {{app}} {{dsp}} -o build/reverb_test -lm
    ./build/reverb_test
    {{CC}} {{CFLAGS}} tests/p2_test.c {{app}} {{dsp}} -o build/p2_test -lm
    ./build/p2_test

# Reverb clipping, measured on the float engine. Host and device compile
# the same source. Exit 1 means the overlapping gestures distort and the
# spaced pair does not.
clip:
    @mkdir -p build/clip
    @for f in dsp/engine/*.c; do o=${f##*/}; o=build/clip/${o%.c}.o; {{CC}} -O2 -std=c11 -w -ffp-contract=off -I{{base}}/include -Idsp/engine -c $f -o $o || exit 1; done
    {{CC}} -O2 -std=c11 -Wall -Wextra -Wshadow -ffp-contract=off -I{{base}}/include -Iapp -Idsp/engine tests/reverb_clip.c build/clip/*.o -o build/reverb_clip -lm
    ./build/reverb_clip

# Host render of the old reverb take, as a 16-bit wav. The device
# REC button does not play it. Pass a USB recording to line the two up:
#   just rec ~/julie-rec.wav
rec device='':
    @mkdir -p build/rec out
    @for f in dsp/engine/*.c app/audio_output.c app/instrument.c app/selftest.c app/synth/strip.c; do o=${f##*/}; o=build/rec/${o%.c}.o; {{CC}} -O2 -std=c11 -w -ffp-contract=off -I{{base}}/include -Iapp -Iapp/synth -Idsp/engine -c $f -o $o || exit 1; done
    {{CC}} -O2 -std=c11 -Wall -Wextra -Wshadow -ffp-contract=off -I{{base}}/include -Iapp -Iapp/synth -Idsp/engine tests/rec_wav.c build/rec/*.o -o build/rec_wav -lm
    ./build/rec_wav out/selftest-host.wav {{device}}

host:
    @mkdir -p build out
    {{CC}} {{CFLAGS}} src/host/main.c {{app}} {{dsp}} -o build/julie-46 -lm
    ./build/julie-46 out/demo.wav

# The browser preview: the two-track engine, built with zig and served on
# http://localhost:8767. Needs zig (no Emscripten); fm1-base is read, not changed.
# One run also builds the FM-1 package from the same sources and puts fm1-base's
# installer beside the page, so the preview you hear and the image you can write
# cannot drift: both carry the same build id. The page's "Install on an FM-1"
# panel is that installer (USB-MIDI, Chrome or Edge), in a frame.
# `just web serve` serves the last build. `just install` is the same thing: the
# preview is where an install starts (its panel), so it opens the same page.
web mode="build":
    #!/usr/bin/env bash
    set -euo pipefail
    if [ "{{ mode }}" != "serve" ]; then
        python3 web/build.py {{ base }}
    fi
    python3 web/serve.py

# Install on an FM-1: the same build, the same page, the same server as `just web`
# (the preview's "Install on an FM-1" panel). Nothing here writes by itself: the
# page asks for MIDI, finds the unit on the cable, and writes when you press Install.
install: web

# FM-1 package, then install that package on the connected FM-1.
# Needs the toolchain from ../fm1-base/tools/setup_toolchain.sh, and the
# unit on USB-MIDI. Release builds still go through ./build.sh.
firmware:
    python3 {{base}}/tools/build.py app
    python3 tools/install.py app/build/julie-46.fwsc

# Delete backup files. Dry run by default; pass "apply" to actually delete.
clear_bak_files mode="dry-run":
    #!/usr/bin/env bash
    set -euo pipefail
    count=$(find . -name '{{ bak_glob }}' -type f | wc -l)
    if [ "$count" -eq 0 ]; then
        echo "No backup files found (pattern: {{ bak_glob }})."
        exit 0
    fi
    find . -name '{{ bak_glob }}' -type f -printf '  %8s  %p\n' | sort -k2
    echo "---"
    echo "Matched $count file(s)."
    if [ "{{ mode }}" != "apply" ]; then
        echo "Dry run only. To delete for real: just clear_bak_files apply"
        exit 0
    fi
    find . -name '{{ bak_glob }}' -type f -delete
    echo "Deleted $count file(s)."



# Only this host diagnostic gets the room and master sample taps.
headroom:
    @mkdir -p build/headroom
    @cp dsp/engine/*.[ch] build/headroom/
    @patch -s -F0 -p0 -d build/headroom < tests/headroom.patch
    {{CC}} {{CFLAGS}} tests/headroom_test.c build/headroom/*.c -o build/headroom_test -lm
    ./build/headroom_test
