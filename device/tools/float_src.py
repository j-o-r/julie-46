#!/usr/bin/env python3
"""Copy the DSP sources for the FM-1 compile and suffix unsuffixed
floating literals. JieLi's clang keeps a bare 1.0 as double and then
calls a soft-double helper. The host sources are left as they are.
"""
import re
import sys
from pathlib import Path

APP = Path(__file__).resolve().parents[1]
LIT = re.compile(
    r"(?<![A-Za-z0-9_.])"
    r"(?:(?:\d+\.\d*|\.\d+)(?:[eE][+-]?\d+)?|\d+[eE][+-]?\d+)"
    r"(?![A-Za-z0-9_])"
)

COPY = [
    (APP.parent / "dsp" / "engine", "engine"),
    (APP / "julie" / "audio_output.c", "app/audio_output.c"),
    (APP / "julie" / "audio_output.h", "app/audio_output.h"),
    (APP / "julie" / "instrument.c", "app/instrument.c"),
    (APP / "julie" / "instrument.h", "app/instrument.h"),
    (APP / "julie" / "midi_router.c", "app/midi_router.c"),
    (APP / "julie" / "midi_router.h", "app/midi_router.h"),
    (APP / "julie" / "edit.c", "app/edit.c"),
    (APP / "julie" / "edit.h", "app/edit.h"),
    (APP / "julie" / "synth", "app/synth"),
    (APP / "julie" / "board" / "device.h", "app/board/device.h"),
]


def suffix(text):
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            j = i + 1
            while j < n:
                if text[j] == "\\":
                    j += 2
                    continue
                if text[j] == c:
                    j += 1
                    break
                j += 1
            out.append(text[i:j])
            i = j
            continue
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(text[i:j])
            i = j
            continue
        if c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(text[i:j])
            i = j
            continue
        m = LIT.match(text, i)
        if m:
            tok = m.group(0)
            nxt = text[m.end():m.end() + 1]
            out.append(tok if nxt in "fFlL" else tok + "f")
            i = m.end()
            continue
        out.append(c)
        i += 1
    return "".join(out)


def files_of(src, rel):
    src = src.resolve()
    if src.is_file():
        return [(src, rel)]
    found = []
    for p in sorted(src.rglob("*")):
        if p.suffix in (".c", ".h") and p.is_file():
            found.append((p, str(Path(rel) / p.relative_to(src))))
    return found


def main(dest):
    dest = Path(dest)
    n = 0
    for src, rel in COPY:
        for path, name in files_of(src, rel):
            target = dest / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(suffix(path.read_text()))
            n += 1
    print(f"float_src: {n} files -> {dest}")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: float_src.py DEST")
    main(sys.argv[1])
