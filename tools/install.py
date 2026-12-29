#!/usr/bin/env python3
"""Install a just-built julie-46 package on the FM-1 over USB-MIDI.

Uses fm1-base's tools/fm1_install.py. If mido and python-rtmidi are missing,
falls back to the ALSA rawmidi stand-in in tools/alsa_mido. Classic protocol
is the default here: a 4 KiB fast-install reply is larger than ALSA's usual
4096-byte rawmidi buffer.

    python3 tools/install.py [PACKAGE]
"""
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
DEFAULT_PKG = REPO / "app" / "build" / "julie-46.fwsc"


def base_dir():
    return REPO / "base" if (REPO / "base" / "tools" / "fm1_install.py").exists() else REPO.parent / "fm1-base"


def have_mido():
    try:
        import mido  # noqa: F401
        import rtmidi  # noqa: F401
        return True
    except ImportError:
        return False


def main(argv):
    pkg = Path(argv[1]).resolve() if len(argv) > 1 else DEFAULT_PKG
    extra = argv[2:] if len(argv) > 2 else []
    if not pkg.is_file():
        raise SystemExit(f"no {pkg}: run `just firmware`")
    base = base_dir()
    installer = base / "tools" / "fm1_install.py"
    if not installer.is_file():
        raise SystemExit(f"no {installer}")
    env = os.environ.copy()
    if not have_mido():
        shim = str(HERE / "alsa_mido")
        env["PYTHONPATH"] = shim + (os.pathsep + env["PYTHONPATH"] if env.get("PYTHONPATH") else "")
        print(f"install  using ALSA rawmidi ({shim}); mido/python-rtmidi are not installed", flush=True)
    cmd = [sys.executable, str(installer), str(pkg), "--yes", "--classic", *extra]
    os.execvpe(cmd[0], cmd, env)


if __name__ == "__main__":
    main(sys.argv)
