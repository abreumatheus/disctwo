"""Cover decoder: every kind of JPEG and PNG against ImageMagick, TIMs against their pixels, then damaged files. See art.sh."""
import os, random, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
import numpy as np
T = 144
D = '/tmp/art'; os.makedirs(D)
run = lambda *a: subprocess.run(a, check=True, capture_output=True).stdout
def picture(w, h, grey=False):      # soft shapes, edges and a little noise
    r = np.random.default_rng(w * h); y, x = np.mgrid[0:h, 0:w] / max(w, h)
    p = np.stack([127 + 90 * np.sin(x * a + y * b + c) for a, b, c in ((5, 3, 0), (2, 9, 1), (8, 7, 2))], 2)
    p[(x - .5) ** 2 + (y - .4) ** 2 < .05] = (230, 40, 30); p[(abs(x - .3) < .1) & (y > .6)] = (20, 60, 200); p += r.normal(0, 6, p.shape)
    f = f'{D}/{w}x{h}.ppm'; open(f, 'wb').write(b'P6 %d %d 255\n' % (w, h) + p.clip(0, 255).astype('u1').tobytes()); return f
def decode(f, piece=8192):
    p = subprocess.run(['build/art-test', {'jpg': '1', 'png': '2', 'tim': '3'}[f[-3:]], f, str(piece)], capture_output=True, timeout=60, env={'ASAN_OPTIONS': 'detect_leaks=0'})      # it allocates nothing, and the leak check is slow
    if p.returncode: raise AssertionError(f'{f}: crashed: ' + p.stderr.decode()[-1500:])
    return p.stderr.decode().split(), p.stdout
def check(name, src, *options, want=None, piece=8192):
    f = f'{D}/{name}'; run('convert', src, *options, f); info, d = decode(f, piece)
    if want: return f'{name:22} {info[0]}', info[0] == want
    w, h = int(info[0]), int(info[1]); W, H = map(int, run('identify', '-format', '%w %h', f).split())
    got = np.frombuffer(d, '<u2').reshape(h, w); got = np.stack([got >> s & 31 for s in (0, 5, 10)], 2) * 255 / 31
    # The same 3 x 3 samples of the full picture; a JPEG's come from blocks shrunk by up to 8, so average that much
    full = np.frombuffer(run('convert', f, '-background', 'black', '-flatten', '-depth', '8', 'rgb:-'), 'u1').reshape(H, W, 3).astype(float)
    n = 1 if f.endswith('png') else max(1, min(8, max(W, H) // T)); pick = lambda t, s: np.array([[(i * 6 + 2 * k + 1) * s // (t * 6) for k in range(3)] for i in range(t)])
    if n > 1:
        c = np.pad(full, ((1, 0), (1, 0), (0, 0))).cumsum(0).cumsum(1); lo = lambda s: np.clip(np.arange(s) - n // 2, 0, s - 1); hi = lambda s: np.clip(np.arange(s) - n // 2 + n, 1, s); a, b, e, g = lo(H), hi(H), lo(W), hi(W)
        full = (c[b][:, g] - c[a][:, g] - c[b][:, e] + c[a][:, e]) / ((b - a)[:, None, None] * (g - e)[None, :, None])
    ys, xs = pick(h, H), pick(w, W); ref = sum(full[ys[:, j]][:, xs[:, k]] for j in range(3) for k in range(3)) / 9
    e = abs(got - ref).mean(); shape = abs(w / h - W / H) < .03 * W / H and max(w, h) == T
    return f'{name:22} {w}x{h} from {W}x{H}, {info[3]} read, off by {e:.1f} of 255', shape and e < (5.5 if n == 1 and f.endswith('png') else 9)
def tim(w, h, want=None, flags=2, cut=0, piece=8192):
    f = f'{D}/{w}x{h}-{flags}-{cut}-{piece}.tim'; p = np.random.default_rng(w * h).integers(0, 65536, (h, w)).astype('<u2'); open(f, 'wb').write((np.array([16, flags, 12 + w * h * 2, 0, w | h << 16], '<u4').tobytes() + p.tobytes())[:20 + w * h * 2 - cut])
    info, d = decode(f, piece); return f'{os.path.basename(f):22} {" ".join(info)}', info[0] == want if want else info[:2] == [str(w & ~1), str(h)] and d == (p[:, :w & ~1] | 0x8000).tobytes()
def damaged(seed):
    r = random.Random(seed); f = f'{D}/' + SEEDS[seed % len(SEEDS)]; d = bytearray(open(f, 'rb').read())
    if seed % 3 == 0: d = d[:r.randrange(len(d))]
    else:
        for _ in range(r.choice((1, 3, 30))): d[r.randrange(min(len(d), r.choice((200, 1000, len(d)))))] = r.choice((0, 255, r.randrange(256)))
    f = f'{D}/damaged{seed}.' + f[-3:]; open(f, 'wb').write(d); info, _ = decode(f, r.choice((8192, 2048, 777))); os.remove(f); return info[0] not in ('bad', 'big')

if __name__ == '__main__':
    a, b, c, big, wide, tall, small = (picture(*s) for s in ((500, 500), (1000, 1000), (1500, 1500), (1501, 1200), (900, 333), (301, 777), (90, 90)))
    x = picture(1131, 1131); P = ('-interlace', 'JPEG'); S = lambda s: ('-sampling-factor', s)
    jobs = [('420.jpg', a, *S('2x2')), ('444.jpg', b, *S('1x1'), '-quality', '98'), ('422.jpg', b, *S('2x1')), ('440.jpg', a, *S('1x2')), ('411.jpg', a, *S('4x1')), ('1500.jpg', c), ('wide.jpg', wide), ('tall.jpg', tall), ('small.jpg', small),
            ('grey.jpg', a, '-colorspace', 'Gray'), ('p420.jpg', a, *P, *S('2x2')), ('p444.jpg', b, *P, *S('1x1'), '-quality', '98'), ('p1131.jpg', x, *P, *S('1x1')), ('p1500.jpg', c, *P, *S('1x1')), ('pwide.jpg', wide, *P, *S('2x2')), ('ptall.jpg', tall, *P, *S('2x1')), ('pgrey.jpg', a, *P, '-colorspace', 'Gray'),
            ('rgb.png', a), ('1000.png', b), ('wide.png', wide), ('tall.png', tall), ('small.png', small), ('stored.png', a, '-quality', '00'), ('fixed.png', a, '-define', 'png:compression-strategy=4'), ('paeth.png', b, '-quality', '94'), ('average.png', a, '-quality', '93'),
            ('16bit.png', a, '-define', 'png:color-type=2', '-define', 'png:bit-depth=16'), ('alpha.png', a, '-alpha', 'set', '-channel', 'A', '-evaluate', 'set', '50%', '-define', 'png:color-type=6'), ('palette.png', a, '-colors', '200', '-define', 'png:color-type=3', '-define', 'png:bit-depth=8'),
            ('16colours.png', a, '-colors', '16', '-define', 'png:color-type=3', '-define', 'png:bit-depth=4'), ('grey.png', a, '-colorspace', 'Gray', '-define', 'png:color-type=0', '-define', 'png:bit-depth=8'), ('bw.png', a, '-monochrome', '-define', 'png:color-type=0', '-define', 'png:bit-depth=1')]
    refused = [('big.jpg', big, 'big'), ('pbig.jpg', big, 'big', *P), ('big.png', picture(1001, 40), 'big'), ('interlaced.png', a, 'bad', '-interlace', 'PNG'), ('cmyk.jpg', a, 'bad', '-colorspace', 'CMYK')]
    ok = True
    with ThreadPoolExecutor(6) as pool:
        for text, good in [f.result() for f in [pool.submit(check, *j) for j in jobs] + [pool.submit(check, n, s, *o, want=w) for n, s, w, *o in refused] + [pool.submit(check, 'pieces.' + k, a, piece=333) for k in ('jpg', 'png')]]:
            print(' ', text, '' if good else '  <-- WRONG'); ok &= good
        for t in ((144, 144), (144, 96), (99, 144), (2, 1), (145, 10, 'big'), (64, 64, 'bad', 8), (144, 144, 'bad', 2, 1), (144, 144, None, 2, 0, 777)):
            text, good = tim(*t); print(' ', text, '' if good else '  <-- WRONG'); ok &= good
        # restart markers: ffmpeg's encoder writes them between slices
        run('ffmpeg', '-v', 'error', '-i', a, '-c:v', 'mjpeg', '-slices', '8', '-pix_fmt', 'yuvj420p', '-threads', '8', D + '/restart0.jpg'); assert b'\xff\xdd' in open(D + '/restart0.jpg', 'rb').read()
        run('cp', D + '/restart0.jpg', D + '/r.jpg'); i, d = decode(D + '/r.jpg'); j, e = decode(D + '/420.jpg'); e = abs((np.frombuffer(d, '<u2') & 31).astype(int) - (np.frombuffer(e, '<u2') & 31)).mean(); print(f'  restart markers         {i[0]}x{i[1]}, off by {e:.1f} of 31'); ok &= e < 1.5
        SEEDS = ['420.jpg', 'p420.jpg', 'r.jpg', 'rgb.png', 'fixed.png', '16colours.png', 'p444.jpg', 'stored.png', 'pgrey.jpg', '444.jpg', 'paeth.png', '144x144-2-0-8192.tim']
        n = int(sys.argv[1]) if len(sys.argv) > 1 else 1500; shown = sum(pool.map(damaged, range(n)))
    print(f'  {n} damaged files: no crash; {shown} still gave a picture'); print('art:', 'ok' if ok else 'FAILED'); sys.exit(not ok)
