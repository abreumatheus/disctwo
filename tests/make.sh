#!/bin/sh
# Usage: tests/make.sh [SCPH-1001-bios.bin]
# The page that makes music discs, without a browser: its songs, covers and disc images. With a BIOS, a disc is also played in the emulator, with
# pictures in build/test/; build the player first. Needs Node, python3, ffmpeg and bsdtar.
[ -n "$1" ] && BIOS=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
cd "$(dirname "$0")/.." && node tests/make.mjs build/make || exit 1
[ -z "$BIOS" ] && exit
mkdir -p build/test && docker run --rm -v "$PWD:/w:ro" -v "$PWD/build/test:/out" -v "$BIOS:/bios.bin:ro" -w /w disctwo-emu python3 tests/make.py
