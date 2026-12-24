#!/bin/bash
# Usage: tests/mp3-stress.sh   Accuracy + load on clips that target weak spots. Clips are built and run in parallel.
set -eo pipefail; cd "$(dirname "$0")/.."; python3 tests/stress.py; clips="transient loud extremes noise rate48"
one() { set -eo pipefail; echo "== $1"
  lame --quiet -b 320 -m j -q 2 build/$1.wav build/$1.mp3; ffmpeg -v error -y -i build/$1.mp3 -f s16le -acodec pcm_s16le build/$1.ref
  ./build.sh DEFS="-DDUMP -DONLY=1" B=build/s_$1 MP3=build/$1.mp3 >build/$1.log 2>&1 || { cat build/$1.log; exit 1; }
  ./run.sh build/s_$1 -o build/$1.pcm | grep -E "load|retries|FAIL|HAZ|hazards" | sed 's/sim:.*hazards/  hazards/'; python3 tests/cmp.py build/$1.pcm build/$1.ref; }
for c in $clips; do (one $c) >build/$c.txt 2>&1 || echo "FAILED: $c" >>build/$c.txt & done; wait
for c in $clips; do cat build/$c.txt; done; ! grep -l FAILED $(printf 'build/%s.txt ' $clips)
