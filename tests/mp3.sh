#!/bin/bash
# Usage: tests/mp3.sh   Build the dump variant, run it in the simulator, compare its PCM with ffmpeg's decode.
set -eo pipefail; cd "$(dirname "$0")/.."; python3 tools/gentab.py
./build.sh DEFS="-DDUMP -DONLY=1" B=build/dump >build/dump.log 2>&1 || { cat build/dump.log; exit 1; }
ffmpeg -v error -y -i build/clip.mp3 -f s16le -acodec pcm_s16le build/ref.pcm
./run.sh build/dump -o build/gmp3.pcm; python3 tests/cmp.py build/gmp3.pcm build/ref.pcm
