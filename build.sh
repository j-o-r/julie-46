#!/bin/sh
# The firmware, the way the release workflow (and anything else that expects the
# fm1-base layout) calls it. fm1-base is checked out beside this tree as ../fm1-base;
# on CI it is the base/ submodule instead. The app dir is app/, so the repository's
# firmware.json is written here too.
#
#   ./build.sh                       a dev build: app/build/julie-46.fwsc
#   ./build.sh --release X.Y[.Z]     a release: app/build/julie-46-X.Y.fwsc, identity FM-1_46XXYYZZ
#
# Other arguments go to tools/build.py as they are (--no-ble, --sdk DIR).
# Needs the JieLi toolchain (fm1-base's tools/setup_toolchain.sh, or JIELI_TOOLCHAIN);
# the package's three SDK files come from $AC79_SDK or fm1-base's .toolchain/ac79-sdk.
set -e
if [ -d base/tools ] && [ -f base/tools/build.py ]; then BASE=base; else BASE=../fm1-base; fi
exec python3 "$BASE/tools/build.py" app "$@"
