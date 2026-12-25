#!/bin/bash
# Usage: tests/mp3-stress.sh   Accuracy + load on clips that target weak spots. Clips are built and run in parallel.
set -eo pipefail; cd "$(dirname "$0")/.."; python3 tests/stress.py; clips="transient loud extremes noise rate48 mono mono160 rate22 mono22 mono24 mono16 rate11 mono8"
# Mono and MPEG-2 (.5) clips are the dense one again. The delay before the sound: 1105 samples, and the frame that LAME puts first.
one() { set -eo pipefail; echo "== $1"; in=build/clip.wav; delay=1681 right=c1
  case $1 in mono) o="-m m -b 320" delay=2257;; mono160) o="-m m -b 160" delay=2257;; rate22) o="-m j -b 128 --resample 22.05";; mono22) o="-m m -b 64 --resample 22.05";;
    mono24) o="-m m -b 160 --resample 24";; mono16) o="-m m -V 4 --resample 16";; rate11) o="-m j -b 64 --resample 11.025";; mono8) o="-m m -b 16 --resample 8" delay=0;;      # frames too small for it: ffmpeg trims nothing
    *) o="-m j -b 320" in=build/$1.wav delay=2257;; esac
  case $1 in mono*) right=c0;; esac      # ffmpeg turns mono down when it makes it stereo by itself
  lame --quiet $o -q 2 $in build/$1.mp3; ffmpeg -v error -y -i build/$1.mp3 -af "pan=stereo|c0=c0|c1=$right" -f s16le -acodec pcm_s16le build/$1.ref
  ./build.sh DEFS="-DDUMP -DONLY=1" B=build/s_$1 MP3=build/$1.mp3 >build/$1.log 2>&1 || { cat build/$1.log; exit 1; }
  ./run.sh build/s_$1 -o build/$1.pcm | grep -E "load|retries|FAIL|HAZ|hazards" | sed 's/sim:.*hazards/  hazards/'; python3 tests/cmp.py build/$1.pcm build/$1.ref $delay; }
for c in $clips; do (one $c) >build/$c.txt 2>&1 || echo "FAILED: $c" >>build/$c.txt & done; wait
for c in $clips; do cat build/$c.txt; done; ! grep -l FAILED $(printf 'build/%s.txt ' $clips)
