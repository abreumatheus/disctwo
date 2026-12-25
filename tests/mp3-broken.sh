#!/bin/bash
# Usage: tests/mp3-broken.sh   (after tests/mp3.sh and tests/mp3-stress.sh) Damaged and mid-stream MP3 data must neither hang, crash nor derail the decoder.
set -eo pipefail; cd "$(dirname "$0")/.."; clips="joined damaged small"
python3 - <<'P'
import random
r=random.Random(5); d=open('build/clip.mp3','rb').read()
open('build/joined.mp3','wb').write(b'ID3\x04\0\0\0\0\x0b\x38'+r.randbytes(1464)+d[60000:])   # ID3 tag, then a cut inside a frame
b=bytearray(d)
for _ in range(60): b[r.randrange(2000,95000)]=r.randrange(256)
for i in range(4): j=20000*i+15000; b[j:j+r.randrange(1,3000)]=r.randbytes(r.randrange(1,3000))       # lost and extra bytes
open('build/damaged.mp3','wb').write(b)
d=open('build/mono16.mp3','rb').read(); b=bytearray(d)                                               # one granule a frame, other scalefactors
for _ in range(60): b[r.randrange(500,len(d)//2)]=r.randrange(256)
b[8000:8300]=r.randbytes(77); open('build/small.mp3','wb').write(b)
P
one() { ./build.sh DEFS="-DDUMP -DONLY=1" B=build/s_$1 MP3=build/$1.mp3 >build/$1.log 2>&1 && ./run.sh build/s_$1 -o build/$1.pcm >build/$1.txt 2>&1; }
pids=; for c in $clips; do one $c & pids="$pids $!"; done; for p in $pids; do wait $p; done
python3 - $clips <<'P'
import sys,numpy as np
n=50                                                                     # the last 50 frames come after all damage
for c in sys.argv[1:]:
    size,whole=(576,'mono16') if c=='small' else (1152,'gmp3'); full=np.fromfile('build/%s.pcm'%whole,'<i2').reshape(-1,size,2)
    a=np.fromfile('build/%s.pcm'%c,'<i2').reshape(-1,size,2); e=int(abs(a[-n:].astype(int)-full[-n:]).max()); h=[l for l in open('build/%s.txt'%c) if 'hazards' in l][0].split()[-1]
    print('%s: %d of %d frames decoded, hazards %s, max difference in the last %d: %d'%(c,len(a),len(full),h,n,e)); assert e<=2 and h=='0'
P
