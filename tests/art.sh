#!/bin/sh
# Usage: tests/art.sh [damaged files]   Cover decoder on the PC: every kind of picture, then damaged ones.
cd "$(dirname "$0")/.." && ./build.sh build/art-test >/dev/null && docker run --rm -v "$PWD:/w:ro" -w /w disctwo-emu python3 tests/art.py "$@"
