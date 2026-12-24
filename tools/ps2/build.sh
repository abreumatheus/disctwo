#!/bin/sh
# Usage: tools/ps2/build.sh [card.mcr]   The card is a path from the project root. No PS2 BIOS files or physical cards are used.
set -eu
cd "$(dirname "$0")/../.."
card=${1:-build/card/lite/disctwo-lite_scph-1001_v2.2_slot2.mcr}
if [ ! -f "$card" ]; then python3 tools/mkcard.py; fi
mkdir -p build/ps2
docker build -q -t disctwo-ps2 tools/ps2
docker run --rm --network=none -u "$(id -u):$(id -g)" \
    -e IMAGE_CRC="$(python3 -c 'import sys,zlib; print(hex(zlib.crc32(open(sys.argv[1], "rb").read())))' "$card")" \
    -v "$PWD/tools/ps2:/source:ro" -v "$PWD/$card:/card.mcd:ro" \
    -v "$PWD/build/ps2:/out" disctwo-ps2 sh -ec '
    cp -R /source /tmp/diagnostic
    cd /tmp/diagnostic
    make -s CHECK=1 IMAGE_CRC="$IMAGE_CRC"
    cp CHECK2.ELF /out/
    mkdir /tmp/src
    cp -R /source/. /tmp/src/
    cd /tmp/src
    make -s test
    make -s
    mips64r5900el-ps2-elf-readelf -h CARD2.ELF
    cp CARD2.ELF /out/
    cp "$PS2SDK/LICENSE" /out/PS2SDK.TXT
'
cp "$card" build/ps2/WRITE.MCD
echo "build/ps2/WRITE.MCD is $card"
cp build/card/LICENSE.TXT build/ps2/LICENSE.TXT
cp tools/ps2/README.txt build/ps2/README.TXT
