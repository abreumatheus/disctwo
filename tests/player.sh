#!/bin/sh
# Usage: tests/player.sh SCPH-1001-bios.bin [scenario...]
# Runs the player in Mednafen with test discs, compares the sound with the originals; pictures end up in build/test/.
# LITE=1 tests/player.sh ... tests the player without cover art, with pictures in build/test-lite/.
BIOS=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); shift
cd "$(dirname "$0")/.." && ./build.sh ${LITE:+LITE=1} player build/art-test >/dev/null && mkdir -p build/test${LITE:+-lite} || exit 1
docker run --rm -v "$PWD:/w:ro" -w /tmp disctwo-cc sh -c 'g++ -std=c++20 -I/w/src/player -I/w/src/ps1 -o text /w/tests/text.cpp && ./text' &&
docker run --rm -e LITE -v "$PWD:/w:ro" -v "$PWD/build/test${LITE:+-lite}:/out" -v "$BIOS:/bios.bin:ro" -w /w disctwo-emu python3 tests/player.py "$@"
