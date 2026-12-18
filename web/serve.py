#!/usr/bin/env python3
"""julie-46 has no browser preview.

The sound is the two-track engine in dsp/engine. `just web` stops here.
"""
import sys


def main():
    print(
        "julie-46 has no browser preview. "
        "The sound is the two-track engine in dsp/engine.",
        file=sys.stderr,
    )
    return 0


if __name__ == "__main__":
    main()
