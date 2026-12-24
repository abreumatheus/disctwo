#!/bin/bash
# Usage: tests/flac.sh   Bit-exactness and load of the FLAC decoder on ffmpeg encodes and random files (tests/fuzzflac.py).
set -eo pipefail; cd "$(dirname "$0")/.."; mkdir -p build/ft; python3 tests/stress.py
./build.sh DEFS="-DDUMP -DONLY=8" B=build/ft/base >build/ft/base.log 2>&1 || { grep -i error build/ft/base.log; exit 1; }
one() { set -eo pipefail; f=build/ft/$1                       # name, then a wav + ffmpeg options, or a fuzz seed
  if [ $1 = fuzz ]; then f=build/ft/fuzz$2; python3 tests/fuzzflac.py $2 $f.flac $f.s16 $3; else ffmpeg -v error -y -i build/$2.wav -c:a flac ${@:3} $f.flac; ffmpeg -v error -y -i build/$2.wav -f s16le $f.s16; fi
  mkdir -p $f; cp -p build/ft/base/*.o $f/; touch $f.flac       # only the clip differs: reuse the objects
  ./build.sh DEFS="-DDUMP -DONLY=8" B=$f FLAC=$f.flac >$f.log 2>&1 || { tail -5 $f.log; exit 1; }
  ./run.sh $f -o $f.pcm >$f.txt 2>&1 || true
  printf '%-34s %s %s\n' "$*" "$(cmp $f.pcm $f.s16 >/dev/null && echo EXACT || echo WRONG)" "$(grep -oE 'load.*|in C [0-9]+|hazards [0-9]+|FAILED.*|HAZARD.*|SIM:.*' $f.txt | sort -u | tr '\n' ' ')"; }
export -f one
xargs -P 6 -I{} bash -c 'one {}' <<'L' | sort | tee build/ft/result.txt
l0 clip -compression_level 0
l8 clip -compression_level 8
b4096 clip -compression_level 8 -frame_size 4096 -lpc_coeff_precision 14
fixed clip -lpc_type fixed
transient transient -compression_level 8
loud loud -compression_level 8
extremes extremes -compression_level 5
noise noise -compression_level 5
rate48 rate48 -compression_level 8
side17 anti -compression_level 8 -ch_mode mid_side
order32 rate48 -compression_level 12
fuzz 1
fuzz 2
fuzz 3
fuzz 4
fuzz 5
fuzz 6
fuzz 9 mono
L
[ $(grep -c "EXACT.*hazards 0" build/ft/result.txt) = 18 ] && echo "all 18 exact, no hazards" || { echo FAILED; exit 1; }
