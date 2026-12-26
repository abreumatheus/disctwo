"""Plays test discs in the player, inside the Mednafen emulator, and checks what comes out of the speakers. See player.sh."""
import glob, gzip, itertools, os, re, struct, subprocess, sys, threading, time
import numpy as np
RATE = 44100; V = '-lite' if os.environ.get('LITE') else ''
KEYS = dict(up=('Up', 82), down=('Down', 81), left=('Left', 80), right=('Right', 79), cross=('x', 27), circle=('c', 6), triangle=('v', 25), square=('z', 29),
            start=('Return', 40), select=('Tab', 43), l1=('q', 20), r1=('e', 8), l2=('a', 4), r2=('d', 7))
run = lambda *a, **k: subprocess.run(a, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **k)

# ---- sound made up for the test: chords and noise that never repeat
def music(seconds, seed, rate=RATE):
    r = np.random.default_rng(seed); n = int(seconds * rate); t = np.arange(n) / rate; out = np.zeros((n, 2))
    for _ in range(int(seconds * 6)):
        at, f, pan = r.uniform(0, seconds), 55 * 2 ** r.uniform(0, 6.5), r.uniform(0, 1)
        e = np.where(t >= at, np.exp(-(t - at) * r.uniform(2, 8)), 0); e *= np.minimum(1, np.maximum(0, t - at) * 200)
        out += (e * np.sin(2 * np.pi * f * t + r.uniform(0, 6)))[:, None] * [pan, 1 - pan]
    out += r.normal(0, .05, (n, 2)); return np.round(out / np.abs(out).max() * 22000).astype('<i2')
def wav(path, x, rate=RATE):
    x = np.atleast_2d(x.T).T; d = x.astype('<i2').tobytes(); c = x.shape[1]
    open(path, 'wb').write(b'RIFF' + struct.pack('<I', 36 + len(d)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, c, rate, rate * 2 * c, 2 * c, 16) + b'data' + struct.pack('<I', len(d)) + d)
def decode(path):
    return np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-f', 's16le', '-'], check=True, capture_output=True).stdout, '<i2').reshape(-1, 2)
def disc(d, name, folder):      # a data disc the way computers burn them
    run('xorriso', '-as', 'mkisofs', '-quiet', '-J', '-joliet-long', '-R', '-V', name, '-o', f'{d}/{name}.iso', folder)
    open(f'{d}/{name}.cue', 'w').write(f'FILE "{name}.iso" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n')

# ---- the emulator
class Console:
    screens = itertools.count(20)
    def __init__(self, d, name, *discs, card=None):     # card: start from that memory card instead of the boot disc, with the lid open
        self.d, self.name = d, name
        run('cp', f'/w/build/disctwo{V}.bin', f'/w/build/disctwo{V}.cue', d)
        open(d + '/discs.m3u', 'w').write('\n'.join([*([] if card else [f'disctwo{V}.cue']), *discs]) + '\n')
        os.makedirs(d + '/.mednafen/sav', exist_ok=True)
        if card: run('cp', card, d + '/.mednafen/sav/discs.1.mcr')
        self.env = dict(os.environ, HOME=d, DISPLAY=':%d' % next(Console.screens), SDL_AUDIODRIVER='dummy')
        subprocess.Popen(['Xvfb', self.env['DISPLAY'], '-screen', '0', '960x720x24'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(1)
        pads = [v for k, (_, code) in KEYS.items() for v in (f'-psx.input.port1.gamepad.{k}', f'keyboard 0x0 {code}')]
        self.p = subprocess.Popen(['mednafen', '-force_module', 'psx', '-filesys.fname_sav', '%F.%x', '-psx.bios_na', '/bios.bin', '-psx.bios_sanity', '0', '-psx.region_autodetect', '0', '-psx.region_default', 'na',
            '-video.driver', 'softfb', '-sound.driver', 'sdl', '-sound.rate', str(RATE), '-soundrecord', d + '/rec.wav', *pads, d + '/discs.m3u'], env=self.env, stdout=open(d + '/log', 'w'), stderr=subprocess.STDOUT)
        time.sleep(1)
        if card: self.lid()
        self.x('keydown', 'grave')
        if card:                    # choose Memory Card in the console's menu until the loader has fetched the program
            time.sleep(8)
            def fetched():
                if self.running(): return True
                self.x('keyup', 'grave'); self.press('cross'); self.x('keydown', 'grave')
            self.until(fetched, 45, 1)
        self.until(lambda: self.running() and self.get('frames') > 200, 25, 1); self.x('keyup', 'grave')
    def running(self):              # the player is in memory, unpacked
        exe = open(f'/w/build/disctwo{V}.exe', 'rb').read(); at, = struct.unpack_from('<I', exe, 24); self.look(); return self.ram[at & 0x1fffff:][:2048] == exe[2048:4096]
    def x(self, *a): run('xdotool', *a, env=self.env)
    def key(self, k, hold=.09): self.x('keydown', k); time.sleep(hold); self.x('keyup', k); time.sleep(.12)
    def press(self, *names):
        for n in names: self.key(KEYS[n][0])
    def look(self):                 # the console's memory, by way of a saved state
        for f in glob.glob(self.d + '/.mednafen/mcs/*'): os.remove(f)
        self.key('F5')
        for _ in range(50):
            try: s = gzip.decompress(open(glob.glob(self.d + '/.mednafen/mcs/*')[0], 'rb').read()); i = s.index(b'\x0dMainRAM.data8') + 18; break       # or it is still being written
            except Exception: time.sleep(.05)
        else: raise IndexError('no saved state')
        self.state = s; i = s.index(b'\x0dMainRAM.data8') + 18; self.ram = s[i:i + 2 ** 21]
    def get(self, name, fmt='I', look=True, at=0):
        if name == 'frames': name = 'psyqoFrameCounter'
        if look: self.look()
        v = struct.unpack_from('<' + fmt, self.ram, (SYMS[name] & 0x1fffff) + at); return v[0] if len(v) == 1 else v
    def until(self, test, timeout, every=.4):
        # Seconds of the console, as it runs slower than a real one when the computer is busy. Up to four times as many of ours, in case it hangs.
        start = time.time(); first = None; played = 0
        while time.time() < start + timeout or (played < timeout and time.time() < start + 4 * timeout):
            try:
                if test(): return
                now = self.get('frames', look=False); first = now if first is None else first; played = (now - first) / 60
            except (IndexError, AttributeError): pass
            time.sleep(every)
        self.snap('stuck'); raise AssertionError('timeout')
    def track(self):                # state, title, position in seconds, as on screen
        self.look(); t = self.get('s_t', look=False) & 0x1fffff; text = lambda o, n: self.ram[t + o:t + o + n].split(b'\0')[0].decode('latin1')
        state, played = self.get('s_state', look=False), self.get('s_played', look=False); both = SYMS['s_tracks'] & 0x1fffff
        if state and played < struct.unpack_from('<I', self.ram, t + 248)[0]: t = 2 * both + 276 - t      # the next one is being decoded, the other one is heard
        index, rate, seconds, start, base = struct.unpack_from('<5I', self.ram, t + 236)
        return dict(state=state, title=text(0, 64), artist=text(64, 64), album=text(128, 64), format=text(192, 40), index=index, rate=rate, seconds=seconds, at=(base + played - start) / (rate or 1))     # 0 while a track is being opened
    def picture(self, x, y, w, h):  # part of video memory
        i = self.state.index(b'GPURAM') ; i = self.state.index(struct.pack('<I', 2 ** 20), i) + 4
        return np.frombuffer(self.state[i:i + 2 ** 20], '<u2').reshape(512, 1024)[y:y + h, x:x + w] & 0x7fff
    def seen(self, p):              # is this cover on screen, at full brightness?
        self.look(); h, w = p.shape; return any((self.picture(160 - w // 2, 11 + (144 - h) // 2 + y, w, h) == p).all() for y in (0, 256))
    def cover(self, n, p, limit):   # wait for the cover of track n
        self.until(lambda: self.track()['index'] == n, 20, .1); at = self.get('frames'); self.until(lambda: self.get('s_do') == 2, 9, .05); self.snap(f'loading{n}')
        self.until(lambda: self.seen(p), limit); print('   track %d: cover on screen after about %.0f s' % (n, (self.get('frames') - at) / 60)); self.snap(f'cover{n}')
    def snap(self, name): run('import', '-window', 'root', '-resize', '640x480', f'/out/{self.name}-{name}.png', env=self.env)
    def lid(self): self.key('F8')
    def swap(self, to=None):
        self.lid(); time.sleep(1.5); self.key('F6'); time.sleep(.3); self.lid()
        self.until(lambda: self.get('s_app') and struct.unpack_from('<I', self.ram, (SYMS['s_list'] & 0x1fffff) + LIST_COUNT)[0], 20)
        self.until(lambda: self.track()['state'] == 1, 45)           # every disc starts by itself
    def names(self):                # the list on screen
        self.look(); l = SYMS['s_list'] & 0x1fffff; count, = struct.unpack_from('<I', self.ram, l + LIST_COUNT)
        return [self.ram[l + 12000 + struct.unpack_from('<BxH', self.ram, l + 12 * i)[1]:].split(b'\0')[0].decode('latin1') for i in range(count)]
    def stop(self):
        self.under = self.get('s_under'); self.p.terminate(); self.p.wait()
        d = open(self.d + '/rec.wav', 'rb').read(); return np.frombuffer(d[44:len(d) - (len(d) - 44) % 4], '<i2').reshape(-1, 2).astype(float)
LIST_COUNT = 1000 * 12 + 40000
SYMS = {}
for name, addr in re.findall(r'^ \.(?:bss|data)\.(\w+)\s+0x(\w+)\s+0x\w+ (?:build/player|\S+gpu\.o)', open(f'/w/build/player{V}/map').read(), re.M): SYMS[re.sub(r'^_ZN12_GLOBAL__N_1\d+(\w+?)E$', r'\1', name)] = int(addr, 16)

# ---- comparison: find the original in the recording, allow for a fixed gain and delay, and look at what differs
def compare(rec, ref, what, want):
    ref = ref.astype(float); k = min(len(ref), 3 * RATE); n = 1 << int(np.ceil(np.log2(len(rec) + k)))
    c = np.fft.irfft(np.fft.rfft(rec[:, 0], n) * np.conj(np.fft.rfft(ref[:k, 0], n)), n)[:len(rec)]; at = int(np.argmax(np.abs(c)))
    T = 16; m = min(len(ref), len(rec) - at - T) - T; worst, fit = 1e9, None; err = np.zeros((m - T, 2))
    for ch in (0, 1):
        r = rec[at - T:at + m + T, ch]; X = np.lib.stride_tricks.sliding_window_view(np.pad(ref[:m, ch], T), 2 * T + 1)      # rec[at+i] ~ sum h[j] ref[i+T-j]
        s = slice(T, min(m, 4 * RATE)); h = np.linalg.lstsq(X[s], r[T:][s], rcond=None)[0]
        err[:, ch] = (r[T:T + m] - X[:m] @ h)[:m - T]; fit = h if fit is None else fit
    p = ref[:m - T] ; H = np.abs(np.fft.rfft(fit, 4410)); db = lambda f: 20 * np.log10(H[int(f / 10)] / H[100])
    e = (err ** 2).sum(1); block = RATE // 10; n = len(e) // block; e = e[:n * block].reshape(n, -1).mean(1); worst = np.sqrt(e.max() / 2)
    snr = 10 * np.log10((p ** 2).sum() / (err ** 2).sum())
    print('  %-34s %5.1f s  gain %.3f  difference %5.1f dB, worst 0.1 s %6.1f of 32768  10k %+.2f 15k %+.2f 18k %+.2f dB' % (what, m / RATE, H[100], -snr, worst, db(10000), db(15000), db(18000)))
    assert m > .97 * len(ref) - 2 * T and snr > want, 'sound differs'
    return at

# ---- the discs and what is done with them
def files(d):
    """A disc of files, played from the first to the last while looking into another folder."""
    m = d + '/m'; os.makedirs(m + '/Sub folder'); a, b, c = music(26, 1), music(5, 2, 48000)[:, :1], music(16, 3)
    wav(d + '/a.wav', a[:20 * RATE]); wav(d + '/b.wav', a[20 * RATE:]); wav(m + '/9 nine.wav', b, 48000); wav(d + '/c.wav', c[:8 * RATE]); wav(d + '/d.wav', c[8 * RATE:])
    run('flac', '-s', '-T', 'TITLE=Can\u00e7\u00e3o', '-T', 'ARTIST=Jo\u00e3o', '-T', 'album=Disco', '-o', m + '/01 - Come\u00e7o.flac', d + '/a.wav'); run('flac', '-s', '-o', m + '/02 - the rest.flac', d + '/b.wav')
    run('lame', '-b', '320', '--id3v2-utf16', '--tt', 'Tr\u00eas', '--ta', 'Someone', '--tl', 'An album', d + '/c.wav', m + '/10 - three.mp3'); run('lame', '-b', '320', d + '/d.wav', m + '/11 - four.mp3')
    run('ffmpeg', '-i', d + '/b.wav', '-c:a', 'flac', '-sample_fmt', 's32', '-bits_per_raw_sample', '24', m + '/12 - 24 bit.flac')
    wav(m + '/Sub folder/inside.wav', a[:RATE]); open(m + '/notes.txt', 'w').write('no'); open(m + '/._9 nine.wav', 'w').write('no')
    disc(d, 'MUSIC', m); e = Console(d, 'files', 'MUSIC.cue'); e.snap('boot'); e.swap(); e.snap('list')
    names = e.names()
    assert names == ['Sub folder', '01 - Come\u00e7o', '02 - the rest', '9 nine', '10 - three', '11 - four', '12 - 24 bit'], names
    e.until(lambda: e.track()['at'] > 1.5, 15); t = e.track(); print('  ', t); e.snap('playing')
    assert (t['title'], t['artist'], t['album'], t['seconds']) == ('Can\u00e7\u00e3o', 'Jo\u00e3o', 'Disco', 20), t
    e.press('circle', 'up', 'cross'); e.until(lambda: e.get('s_list', at=LIST_COUNT) == 1, 10); e.snap('folder'); e.press('circle'); e.until(lambda: e.get('s_list', at=LIST_COUNT) == 7, 10)      # the first one only leaves the now playing screen
    e.until(lambda: e.track()['title'] == 'Tr\u00eas', 45, 1); time.sleep(1); t = e.track(); print('  ', t); e.snap('mp3'); assert (t['artist'], t['album'], t['seconds']) == ('Someone', 'An album', 8), t
    e.until(lambda: e.track()['state'] == 0, 30, 1); e.snap('end'); rec = e.stop()
    at = [compare(rec, a, 'two FLACs without a gap', 45)]
    n = len(b); up = np.fft.irfft(np.fft.rfft(b[:, 0].astype(float)), 16 * n) * 16; step = round(48000 * 4096 / RATE) / 4096     # the SPU's nearest rate
    b44 = np.interp(np.arange(int(n / step)) * step * 16, np.arange(16 * n), up); at += [compare(rec, np.stack([b44, b44], 1), '48 kHz mono WAV', 15)]
    at += [compare(rec, np.concatenate([decode(m + '/10 - three.mp3'), decode(m + '/11 - four.mp3')]), 'two MP3s without a gap', 45)]
    print('   gaps between them: %.2f s, %.2f s; decoder too late: %d' % ((at[1] - at[0]) / RATE - 26, (at[2] - at[1]) / RATE - 5, e.under)); assert e.under == 0 and at == sorted(at)

def audio(d):
    """An audio CD."""
    a = music(19, 4); wav(d + '/cd.wav', a)
    open(d + '/CD.cue', 'w').write('FILE "cd.wav" WAVE\n' + ''.join('  TRACK %02d AUDIO\n    INDEX 01 00:%02d:00\n' % t for t in ((1, 0), (2, 8), (3, 13))))
    e = Console(d, 'audio', 'CD.cue'); e.swap(); e.snap('list'); assert e.get('s_list', at=LIST_COUNT, look=False) == 3
    second = lambda: (e.track()['title'], e.get('s_cdSecond', look=False))
    e.until(lambda: second() == ('Track 02', 2), 25); e.snap('playing')
    e.until(lambda: e.track()['state'] == 0, 20)                 # plays to the end of the disc and stops
    e.press('down', 'cross'); e.until(lambda: second() == ('Track 02', 1), 10); e.press('start'); time.sleep(1); assert e.track()['state'] == 2; s = second(); time.sleep(1); assert second() == s; e.snap('paused')
    e.press('start'); e.until(lambda: second() == ('Track 02', s[1] + 1), 10); e.press('r1'); e.until(lambda: second() == ('Track 03', 1), 10); e.press('l1'); e.until(lambda: second()[0] == 'Track 02', 10)
    rec = e.stop(); compare(rec, a[:-RATE // 5], 'audio CD', 60)

def controls(d, i):
    """Seek and pause in track i."""
    e, refs = Console_with_long_tracks(d, 'controls%d' % i); i and e.press('circle', *['down'] * i, 'cross')
    def heard(near):                                            # where in the original is what is coming out now?
        time.sleep(3); t = e.track(); d_ = open(d + '/rec.wav', 'rb').read(); r = np.frombuffer(d_[44:len(d_) - len(d_) % 4], '<i2').reshape(-1, 2)[-RATE:, 0].astype(float); x = refs[i][:, 0].astype(float)
        n = 1 << 22; c = np.abs(np.fft.irfft(np.fft.rfft(x, n) * np.conj(np.fft.rfft(r, n)), n)); at = c.argmax() / RATE + 1
        print('   track %d: screen says %.1f s, heard about %.1f s, wanted %.1f s, clear %.0fx' % (t['index'] + 1, t['at'], at, near, c.max() / np.median(c)))
        assert t['index'] == i and abs(t['at'] - at) < 1.2 and abs(at - near) < 3.5 and c.max() > 20 * np.median(c)
    e.until(lambda: e.track()['at'] > 1, 15); p = e.track()['at']; e.press('r2', 'r2'); heard(p + 23.5); p = e.track()['at']; e.press('l2'); heard(p - 6.5)
    e.press('start'); time.sleep(.5); p = e.track(); time.sleep(1); assert e.track() == p and p['state'] == 2; e.snap('paused'); e.press('start'); heard(p['at'] + 3); e.stop(); assert e.under == 0
def Console_with_long_tracks(d, name):
    m = d + '/m'; os.mkdir(m); refs = [music(50, s) for s in (5, 6, 7)]
    for i, x in enumerate(refs): wav('%s/%d.wav' % (d, i), x)
    run('flac', '-s', '-o', m + '/1.flac', d + '/0.wav'); run('lame', '-b', '320', d + '/1.wav', m + '/2.mp3'); run('cp', d + '/2.wav', m + '/3.wav'); disc(d, 'LONG', m); e = Console(d, name, 'LONG.cue'); e.swap(); return e, refs
def flac(d): controls(d, 0)
def mp3(d): controls(d, 1)
def wave(d): controls(d, 2)
def skip(d):
    """Next, previous, and opening the lid while playing."""
    e, _ = Console_with_long_tracks(d, 'skip'); now = lambda i, at: e.until(lambda: e.track()['index'] == i and e.track()['at'] > at, 15)
    now(0, 1); e.press('r1'); now(1, 1); e.press('r1'); now(2, 4); e.press('l1', 'l1'); now(1, .1); e.press('l1'); now(0, .5)     # the first L1 only goes back to the start
    e.lid(); e.until(lambda: e.track()['state'] == 0, 10); e.snap('lid open'); e.lid(); e.until(lambda: e.get('s_list', at=LIST_COUNT) == 3, 20); now(0, 1); e.stop(); assert e.under == 0

def lid(d):
    """Starting from the memory card with the lid open. Needs tools/mkcard.py first, and the BIOS that the card is for."""
    card = '/w/build/card/' + ('lite/disctwo-lite' if V else 'full/disctwo') + '_scph-1001_v2.2_slot2.mcr'
    assert os.path.getmtime(card) > os.path.getmtime(f'/w/build/disctwo{V}.exe'), 'run tools/mkcard.py first'
    a = music(19, 4); wav(d + '/cd.wav', a); open(d + '/CD.cue', 'w').write('FILE "cd.wav" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n')
    e = Console(d, 'lid', 'CD.cue', card=card); reading = lambda: e.get('s_hold', 'B')
    def quiet(seconds):             # leaves the drive alone
        seen = []
        for _ in range(int(seconds / .5)): seen.append(reading()); time.sleep(.3)
        assert not any(seen), seen
    e.snap('open'); quiet(6)
    e.lid(); e.until(reading, 5, .1); e.lid(); e.until(lambda: not reading(), 3); quiet(3); e.snap('open again')     # opened while it looks for the disc
    e.lid(); e.until(lambda: e.get('s_state') == 1 and e.get('s_cdSecond', look=False) >= 5, 45); e.snap('playing')
    compare(e.stop(), a[RATE // 4:4 * RATE], 'audio CD, started from the card', 60)

def bad(d):
    """A disc that can't be read: gives up once, and carries on with the next disc."""
    m = d + '/m'; os.mkdir(m); wav(m + '/a.wav', music(1, 1)); disc(d, 'BAD', m); iso = bytearray(open(d + '/BAD.iso', 'rb').read())
    for i in range(16, 32):         # the top folder is supposed to be on the audio track
        if iso[i * 2048] in (1, 2): iso[i * 2048 + 158:i * 2048 + 162] = struct.pack('<I', len(iso) // 2048 + 160)
    open(d + '/BAD.iso', 'wb').write(iso); wav(d + '/cd.wav', music(9, 2)); open(d + '/CD.cue', 'w').write('FILE "cd.wav" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n')
    open(d + '/BAD.cue', 'a').write('FILE "cd.wav" WAVE\n  TRACK 02 AUDIO\n    PREGAP 00:02:00\n    INDEX 01 00:00:00\n')
    e = Console(d, 'bad', 'BAD.cue', 'CD.cue'); reading = lambda: e.get('s_hold', 'B')
    e.lid(); time.sleep(1.5); e.key('F6'); time.sleep(.3); e.lid(); e.until(reading, 10, .1); e.x('keydown', 'grave'); e.until(lambda: not reading(), 60, .1); e.x('keyup', 'grave'); e.press('cross', 'circle', 'start')
    seen = []
    for _ in range(12): seen.append(reading()); time.sleep(.3)
    e.snap('given up'); assert not any(seen), seen
    e.swap(); assert e.get('s_list', at=LIST_COUNT, look=False) == 1; e.stop()

def id3(version, frames, unsync=False):
    """A tag as some programs write it. frames: (id, contents)"""
    safe = lambda n: bytes(n >> s & 127 for s in (21, 14, 7, 0)); body = b''
    for name, x in frames: body += name.encode() + (struct.pack('>I', len(x))[1:] if version == 2 else (safe(len(x)) if version == 4 else struct.pack('>I', len(x))) + b'\0\0') + x
    if unsync: body = re.sub(b'\xff(?=[\x00\xe0-\xff])', b'\xff\0', body)
    return b'ID3' + bytes([version, 0, 128 * unsync]) + safe(len(body)) + body
def cover(d):
    """Covers are loaded while the music plays, and kept from track to track."""
    e, a, big_, png_, _, _ = covers(d, 'cover')
    e.cover(1, big_, 15)
    e.until(lambda: e.track()['index'] == 2, 45, .1); assert e.seen(big_), 'not kept'; time.sleep(1); assert e.seen(big_) and e.get('s_do') == 3; e.snap('long title')
    e.until(lambda: e.track()['index'] == 3, 10); e.cover(3, png_, 25); e.until(lambda: e.track()['at'] > 15, 40)
    rec = e.stop(); compare(rec, a, 'two FLACs while a cover loads', 45); compare(rec, decode(d + '/c.mp3')[:13 * RATE], 'MP3 while a cover loads', 45); print('   decoder too late: %d' % e.under); assert e.under == 0
def cover2(d):
    """Covers that can't be shown, looking at the list while one loads, and skipping."""
    e, _, big_, _, wide_, old_ = covers(d, 'cover2'); doing = lambda: e.get('s_do')
    e.press('circle', 'down', 'down', 'down', 'cross'); e.until(lambda: e.track()['title'] == 'Fourth' and doing() == 4, 15); e.snap('too large'); e.press('r1'); e.until(lambda: e.track()['index'] == 5 and doing() == 0, 10); e.snap('none')
    e.press('r1'); e.until(lambda: e.track()['title'] == 'Sixth', 10); e.press('circle', 'left', 'cross'); e.until(lambda: e.get('s_list', at=LIST_COUNT) == 1, 10); e.press('circle'); e.until(lambda: e.get('s_list', at=LIST_COUNT) == 9, 10); e.until(lambda: doing() == 3, 20)   # look into a folder meanwhile
    e.press('up'); time.sleep(2.2); assert not e.seen(wide_), 'should show the list'; e.snap('list'); e.until(lambda: e.seen(wide_), 14); e.snap('wide'); e.press('select'); time.sleep(2.2); assert not e.seen(wide_); e.press('select'); time.sleep(.5); assert e.seen(wide_)
    e.press('r1'); e.until(lambda: e.track()['index'] == 7 and doing() == 4, 10); e.snap('damaged'); e.press('r1'); e.cover(8, old_, 25)
    e.press('l1', 'l1'); time.sleep(.2); e.press('r1'); e.until(lambda: e.track()['index'] == 8 and e.seen(old_), 15); e.stop(); print('   decoder too late: %d' % e.under); assert e.under == 0     # away from it and back
def cover3(d):
    """A large cover at the start of an MP3, which leaves the least time for it."""
    m = d + '/m'; os.makedirs(m); wav(d + '/a.wav', music(30, 14)); run('lame', '-t', '-b', '320', d + '/a.wav', d + '/a.mp3')
    run('convert', '-size', '1000x1000', 'plasma:red-navy', '-seed', '4', '-attenuate', '.3', '+noise', 'Gaussian', '-quality', '90', d + '/c.jpg'); read = lambda f: open(f, 'rb').read()
    open(m + '/1.mp3', 'wb').write(id3(3, [('APIC', b'\0image/jpeg\0\3\0' + read(d + '/c.jpg'))]) + read(d + '/a.mp3'))
    disc(d, 'COVER', m); e = Console(d, 'cover3', 'COVER.cue'); e.swap(); e.until(lambda: e.get('s_do') == 3, 40); e.until(lambda: e.track()['at'] > 21, 30)
    rec = e.stop(); print('   decoder too late: %d' % e.under); compare(rec, decode(d + '/a.mp3')[:20 * RATE], 'MP3 that starts with a cover', 45); assert e.under == 0
def covers(d, name):
    m = d + '/m'; os.makedirs(m + '/Sub folder'); a, b, c = music(24, 11), music(34, 12), music(4, 13); read = lambda f: open(f, 'rb').read()
    def art(name, size, *options):
        run('convert', '-size', size, 'plasma:red-navy', '-seed', '4', '-fill', 'white', '-draw', 'circle 200,200 200,120', *options, f'{d}/{name}'); f = f'{d}/{name}'
        p = subprocess.run(['build/art-test', '1' if name.endswith('jpg') else '2', f], capture_output=True, env={'ASAN_OPTIONS': 'detect_leaks=0'}); w = p.stderr.decode().split()
        return f, w[0] if len(w) == 1 else np.frombuffer(p.stdout, '<u2').reshape(int(w[1]), int(w[0])) & 0x7fff
    big, big_ = art('big.jpg', '1000x1000', '-quality', '92'); back, _ = art('back.jpg', '320x320', '-negate'); png, png_ = art('p.png', '500x500', '-blur', '0x2', '-alpha', 'off', '-depth', '8'); wide, wide_ = art('wide.jpg', '900x600', '-interlace', 'JPEG'); huge, _ = art('huge.jpg', '1501x400'); assert _ == 'big'; old, old_ = art('old.jpg', '300x300')
    wav(d + '/a.wav', a[:20 * RATE]); wav(d + '/b.wav', a[20 * RATE:]); wav(d + '/c.wav', b); wav(d + '/s.wav', c)
    run('flac', '-s', '--picture', '4||||' + back, '--picture', '3||||' + big, '-T', 'TITLE=First', '-T', 'ARTIST=Someone', '-T', 'ALBUM=An album', '-o', m + '/1.flac', d + '/a.wav'); run('flac', '-s', '-T', 'TITLE=A second title that is rather long', '--picture', '3||||' + big, '-o', m + '/2.flac', d + '/b.wav')
    run('lame', '-t', '-b', '320', d + '/c.wav', d + '/c.mp3'); run('lame', '-t', '-b', '320', d + '/s.wav', d + '/s.mp3'); mp3, short = read(d + '/c.mp3'), read(d + '/s.mp3')
    pic = lambda f, kind=3, mime=b'image/jpeg': b'\0' + mime + b'\0' + bytes([kind]) + b'\0' + read(f)
    open(m + '/3.mp3', 'wb').write(id3(3, [('TIT2', b'\0Third'), ('APIC', pic(png, 3, b'image/png'))], True) + mp3)
    open(m + '/4.mp3', 'wb').write(id3(4, [('APIC', pic(huge)), ('TIT2', b'\0Fourth')]) + short); wav(m + '/5.wav', c)
    open(m + '/6.mp3', 'wb').write(id3(4, [('TIT2', b'\3Sixth'), ('APIC', b'\1image/jpeg\0\0\xff\xfea\0\0\0' + read(wide))]) + mp3)
    open(m + '/7.mp3', 'wb').write(id3(3, [('APIC', pic(big)[:100] + bytes(5000))]) + short); open(m + '/8.mp3', 'wb').write(id3(2, [('PIC', b'\0JPG\3\0' + read(old)), ('TT2', b'\0Eighth')]) + mp3)
    wav(m + '/Sub folder/inside.wav', c); disc(d, 'COVERS', m); e = Console(d, name, 'COVERS.cue'); e.swap(); return e, a, big_, png_, wide_, old_

def tim(d):
    """TIM covers: there with the music, and only loaded again when the picture is another one."""
    m = d + '/m'; os.makedirs(m); x = [music(s, 80 + s) for s in (9, 10, 11, 12, 8)]
    def pic(i, w=144):              # the first rows are black in all of them
        r = np.random.default_rng(i).integers(0, 32768, (w, w)).astype('<u2'); r[:20] = 0; open(f'{d}/{i}.tim', 'wb').write(struct.pack('<5I', 16, 2, 12 + w * w * 2, 0, w | w << 16) + r.tobytes()); return r
    raw = [pic(0), pic(1), pic(2)]; pic(3, 160); art = [0, 0, 1, 2, 2]; read = lambda f: open(f, 'rb').read()
    for i, a in enumerate(art):
        wav(f'{d}/{i}.wav', x[i])
        if i < 3: run('lame', '-t', '-b', '320', f'{d}/{i}.wav', f'{d}/{i}.mp3'); open(f'{m}/{i}.mp3', 'wb').write(id3(3, [('TIT2', b'\0Song %d' % i), ('APIC', b'\0image/tim\0\3\0' + read(f'{d}/{a}.tim'))], i == 2) + read(f'{d}/{i}.mp3'))
        else: run('flac', '-s', '--picture', f'3|image/tim||144x144x16|{d}/{a}.tim', '-o', f'{m}/{i}.flac', f'{d}/{i}.wav')
    wav(d + '/5.wav', music(4, 90)); run('flac', '-s', '--picture', f'3|image/tim||160x160x16|{d}/3.tim', '-o', m + '/5.flac', d + '/5.wav')
    disc(d, 'TIM', m); e = Console(d, 'tim', 'TIM.cue'); e.swap(); since = None
    for i, a in enumerate(art):
        e.until(lambda: e.track()['index'] == i, 30, .1); at = e.track()['at']; same = i and a == art[i - 1]
        if same: assert e.seen(raw[a]) and e.get('s_since', look=False) == since, 'loaded again'
        else: e.until(lambda: e.seen(raw[a]), 10, .1)
        since = e.get('s_since', look=False); print('   song %d: %s, seen %.1f s into it' % (i + 1, 'kept' if same else 'loaded', e.track()['at'])); e.snap(str(i + 1))
    e.until(lambda: e.track()['index'] == 5 and e.get('s_do') == 4, 30, .1); e.snap('too large'); e.press('l1'); e.until(lambda: e.track()['index'] == 4 and e.seen(raw[2]), 10, .1)
    rec = e.stop(); at = [compare(rec, decode(f'{d}/{i}.mp3') if i < 3 else x[i], f'song {i + 1}', 45) for i in range(5)]; print('   decoder too late: %d' % e.under); assert e.under == 0 and at == sorted(at)

def visuals(d):
    """The moving pictures, from while a large cover is loading; the sound stays as it is, and the cover and the list come back."""
    m = d + '/m'; os.mkdir(m); wav(d + '/a.wav', music(70, 23)); run('lame', '-t', '-b', '320', d + '/a.wav', d + '/a.mp3'); read = lambda f: open(f, 'rb').read()
    run('convert', '-size', '1000x1000', 'plasma:red-navy', '-seed', '4', '-attenuate', '.3', '+noise', 'Gaussian', '-quality', '90', d + '/c.jpg')
    open(m + '/1.mp3', 'wb').write(id3(3, [('TIT2', b'\0Visible'), ('APIC', b'\0image/jpeg\0\3\0' + read(d + '/c.jpg'))]) + read(d + '/a.mp3'))
    run('cp', d + '/a.mp3', m + '/2.mp3'); disc(d, 'SEEN', m); e = Console(d, 'visuals', 'SEEN.cue'); e.swap(); e.until(lambda: e.get('s_do') == 2, 9, .05)
    for name in 'tunnel', 'flower', 'globe':
        e.press('right'); time.sleep(1); a, f = e.get('s_time'), e.get('frames'); time.sleep(3); e.snap(name); a, f = e.get('s_time') - a, e.get('frames') - f
        print('   %s: %.0f pictures per second' % (name, a * 60 / f)); assert a * 60 / f > 18 and e.get('s_do') == 2
        def drawn():                # not yet, if one of them was just being drawn
            e.look(); both = [e.picture(0, y, 320, 200) for y in (0, 256)]; return (both[0] != both[1]).any() and all((p != 0).sum() > 500 for p in both)
        e.until(drawn, 2, .1)
    e.press('right'); e.until(lambda: e.get('s_do') == 3, 30); time.sleep(1); e.snap('cover'); a = e.get('s_time'); time.sleep(1); assert e.get('s_time') == a
    e.press('left'); time.sleep(1); assert e.get('s_time') > a; e.press('square'); time.sleep(.7); e.snap('help'); e.press('square'); e.press('up'); time.sleep(1); e.snap('list'); a = e.get('s_time'); time.sleep(.5); assert e.get('s_time') == a
    e.until(lambda: e.track()['at'] > 31, 30, .5); e.press('start', 'select'); time.sleep(1); e.snap('paused'); e.press('right'); time.sleep(.7); e.snap('back'); e.look()       # paused, the clock doesn't draw the screen again
    title = 25 | 25 << 5 | 27 << 10; assert any((e.picture(60, y + 168, 200, 16) == title).sum() > 100 for y in (0, 256)), 'nothing on screen after the visuals'
    e.press('start', 'right'); time.sleep(2); still = {}
    for b in 'r2', 'l2', 'r1', 'l1':
        e.press(b); end = time.time() + 4; still[b] = 0
        while time.time() < end: e.look(); still[b] = max(still[b], e.get('frames', look=False) - e.get('s_drawn', look=False))
    print('   frames without a new picture:', still)
    rec = e.stop(); print('   decoder too late: %d' % e.under); compare(rec, decode(d + '/a.mp3')[:30 * RATE], 'MP3 with visuals', 45); assert e.under == 0 and max(still.values()) < 20

def low(d):
    """MP3s in mono and with low sample rates: how long they are, how they sound, and jumping around in one."""
    m = d + '/m'; os.mkdir(m); x = music(40, 21)
    wav(d + '/a.wav', x[:6 * RATE]); wav(d + '/b.wav', x[6 * RATE:12 * RATE]); wav(d + '/c.wav', x)
    for f, o in (('1', '-m m -b 128'), ('2', '-m m -b 160'), ('3', '-m m -b 64 --resample 22.05'), ('4', '-m j -V 4 --resample 22.05'), ('5', '-m m -b 24 --resample 11.025')):
        run('lame', *o.split(), d + '/%s.wav' % {'1': 'a', '2': 'b', '3': 'a', '4': 'b', '5': 'c'}[f], f'{m}/{f}.mp3')
    def pcm(f): return np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', f'{m}/{f}.mp3', '-af', 'pan=stereo|c0=c0|c1=' + ('c1' if f == '4' else 'c0'), '-ar', str(RATE), '-f', 's16le', '-'], check=True, capture_output=True).stdout, '<i2').reshape(-1, 2)
    disc(d, 'LOW', m); e = Console(d, 'low', 'LOW.cue'); e.swap(); seen = {}
    def look():
        t = e.track(); seen.setdefault(t['index'], (t['rate'], t['seconds'], t['format'])); return t['index'] == 4 and t['at'] > 1
    e.until(look, 60); e.snap('playing'); print('  ', seen); assert [seen[i][:2] for i in range(5)] == [(44100, 6), (44100, 6), (22050, 6), (22050, 6), (11025, 40)], seen
    p = e.track()['at']; e.press('r2', 'r2'); time.sleep(3); t = e.track(); rec = e.stop(); tail, long = rec[-RATE:, 0], pcm('5')[:, 0].astype(float); n = 1 << 22
    c = np.abs(np.fft.irfft(np.fft.rfft(long, n) * np.conj(np.fft.rfft(tail, n)), n))[:len(long)]; at = c.argmax() / RATE + 1; print('   after two jumps: screen says %.1f s, heard about %.1f s, wanted %.1f s, clear %.0fx' % (t['at'], at, p + 23.5, c.max() / np.median(c)))
    at_ = [compare(rec, np.concatenate([pcm('1'), pcm('2')]), 'two mono MP3s without a gap', 45), compare(rec, pcm('3'), '22 kHz mono MP3', 10), compare(rec, pcm('4'), '22 kHz stereo VBR MP3', 10)]
    assert at_ == sorted(at_) and e.under == 0 and abs(t['at'] - at) < 1.2 and abs(at - p - 23.5) < 3.5 and c.max() > 10 * np.median(c)

def playlist(d):
    """playlist.m3u sets the order and can name the songs, whatever wrote it, and is the first entry of the top level; then a disc without one, with its music further down."""
    m = d + '/m'; os.makedirs(m + '/Album One'); os.makedirs(m + '/\u00c1lbum'); x = [music(5, s) for s in range(30, 35)]; long = 'long name ' * 12
    wav(m + '/\u00c1lbum/tr\u00eas.wav', x[0]); wav(d + '/1.wav', x[1]); wav(d + '/2.wav', x[2]); wav(d + '/3.wav', x[3]); wav(f'{m}/\u00c1lbum/{long}.wav', x[4])
    run('lame', '-b', '320', d + '/1.wav', m + '/root song.mp3'); run('lame', '-b', '320', d + '/2.wav', m + '/Album One/02 - two.mp3'); run('flac', '-s', '-o', m + '/Album One/01 - Come\u00e7o.flac', d + '/3.wav')
    named = ['01 - Some\\thing \u00e9', 'title ' * 20]      # the others keep the names of their files
    lines = ['\ufeff#EXTM3U', '#EXTINF:5, ' + named[0], '#EXTGRP:x', '\u00e1lbum\\tr\u00eas.wav', '', './root song.mp3', '#EXTINF:5,Gone', 'gone/nothing.mp3', '/Album One/02 - TWO.MP3', '#EXTINF:5', 'LATIN', '#EXTINF:5,', 'nothing.flac',
             f'\u00c1lbum/{long}.wav', '#EXTINF:-1,' + named[1], 'root song.mp3']
    open(m + '/Playlist.m3u', 'wb').write('\r\n'.join(lines).encode().replace(b'LATIN', 'Album One/01 - Come\u00e7o.flac'.encode('latin1')))
    n = d + '/n'; os.makedirs(n + '/Artwork/Back'); os.makedirs(n + '/Music/CD 1'); open(n + '/Artwork/Back/a.txt', 'w').write('no'); wav(n + '/Music/CD 1/1 first.wav', x[0]); wav(n + '/Music/CD 1/2 second.wav', x[1])
    disc(d, 'LISTED', m); disc(d, 'FOLDERS', n); e = Console(d, 'playlist', 'LISTED.cue', 'FOLDERS.cue'); e.swap(); e.snap('start'); order = e.names(); print('  ', [o[:12] for o in order])
    assert order[:4] == [named[0], 'root song', '02 - two', '01 - Come\u00e7o'] and order[4][:90] == long[:90] and order[5:] == [named[1][:39]] and e.track()['index'] == 0 and e.track()['title'] == named[0], order
    e.until(lambda: e.track()['index'] == 1 and e.track()['at'] > .3, 20, .1)       # the first MP3 keeps the console busy for 0.3 s, and buttons pressed then are lost
    e.press('circle', 'circle'); top = lambda: e.names() == ['Playlist', 'Album One', '\u00c1lbum', 'root song']; e.until(top, 10); e.snap('top')
    e.press('cross'); e.until(lambda: e.names() == order, 10); e.press('circle'); e.until(top, 10); e.press('circle'); e.until(lambda: e.names() == order, 10); time.sleep(1); e.snap('list')
    e.until(lambda: e.track()['index'] == 5, 40); e.swap(); e.until(lambda: e.track()['title'] == '1 first', 10); assert e.names() == ['1 first', '2 second']; e.snap('folders'); e.press('circle', 'circle', 'circle'); e.until(lambda: e.names() == ['Artwork', 'Music'], 10)
    rec = e.stop(); two = decode(m + '/Album One/02 - two.mp3')
    at = [compare(rec, r, what, 45) for r, what in ((x[0], '1st, WAV'), (two, '3rd, MP3'), (x[3], '4th, FLAC'), (x[4], '5th, long name'))]; assert at == sorted(at), at; assert e.under == 0

def plays(e, n, second):
    """Which songs are heard from now on, up to the n-th one. A song that starts again counts again."""
    seen = []; last = None
    def look():
        nonlocal last
        t = e.track(); at = t['index'], second(t)
        if t['state'] == 1 and (last is None or at[0] != last[0] or at[1] < last[1] - 1): seen.append(at[0])
        if t['state'] == 1: last = at
        return len(seen) == n or not t['state']
    e.until(look, 60, .1); return seen
def again(e, n):
    """Jumps past the end of a song that repeats: it starts again. Three times, as one press may get lost."""
    for _ in range(3): e.press('r2'); time.sleep(1.3); index = e.track()['index']; assert index == n, f'jump past the end of {n} went to {index}'
def order(d):
    """Shuffle, repeat and the help window, with files."""
    m = d + '/m'; os.mkdir(m); [wav(f'{m}/{i}.wav', music(4, 40 + i)) for i in range(6)]; disc(d, 'ORDER', m); e = Console(d, 'order', 'ORDER.cue'); e.swap()
    now = lambda: list(struct.unpack_from('<6H', e.ram, SYMS['s_order'] & 0x1fffff)); at = lambda t: t['at']
    e.look(); assert now() == list(range(6)); e.press('triangle', 'triangle', 'triangle'); e.look(); first = now(); cur = e.track()['index']; assert sorted(first) == list(range(6)) and first[0] == cur, first
    time.sleep(.5); e.snap('shuffle'); got = plays(e, 8, at); e.look(); second = now(); print('  ', first, second, got); assert got == first[first.index(got[0]):] + second[:8 - 6 + first.index(got[0])] and second[0] != first[5]
    e.press('triangle'); e.look(); assert now() == list(range(6)); e.press('triangle'); got = plays(e, 4, at); e.snap('repeat one'); print('  ', got); assert len(set(got[1:])) == 1; again(e, got[-1])      # pressed near the end of a song, it takes one more
    e.press('square'); time.sleep(.5); e.snap('help'); e.press('r1', 'circle', 'triangle'); assert e.track()['index'] == got[-1]; e.press('square', 'circle'); time.sleep(.5); e.snap('list')    # only square works in the window
    e.press('square'); time.sleep(.5); e.snap('help on list'); e.press('square', 'triangle', 'triangle', 'triangle'); e.until(lambda: e.track()['state'] == 0, 40); e.snap('end'); e.stop(); assert e.under == 0
def ordercd(d):
    """The same with an audio CD, where the drive goes on by itself."""
    wav(d + '/cd.wav', music(20, 50)); open(d + '/CD.cue', 'w').write('FILE "cd.wav" WAVE\n' + ''.join('  TRACK %02d AUDIO\n    INDEX 01 00:%02d:00\n' % (t + 1, t * 5) for t in range(4)))
    e = Console(d, 'ordercd', 'CD.cue'); e.swap(); second = lambda t: e.get('s_cdSecond', look=False); now = lambda: list(struct.unpack_from('<4H', e.ram, SYMS['s_order'] & 0x1fffff))
    e.press('triangle'); got = plays(e, 3, second); print('   one:', got); assert len(set(got)) == 1; again(e, got[-1])
    e.press('triangle'); got = plays(e, 6, second); print('   all:', got); assert got == [(got[0] + i) % 4 for i in range(6)]
    e.press('triangle'); e.look(); first = now(); got = plays(e, 4, second); print('   shuffle:', first, got); assert got == first; e.stop()

def loud(d):
    """Music with peaks that the treble correction makes 5 dB larger than full scale."""
    m = d + '/m'; os.mkdir(m); n = np.fft.rfft(np.random.default_rng(61).normal(0, 14000, (9 * RATE, 2)), axis=0); n[17000 * 9:] = 0
    a = np.clip(music(9, 60) + np.fft.irfft(n, axis=0), -32768, 32767); a[:RATE] *= np.linspace(0, 1, RATE)[:, None]; a = a.astype('<i2')       # voices fade in, so start softly
    wav(m + '/a.wav', a); disc(d, 'LOUD', m); e = Console(d, 'loud', 'LOUD.cue'); e.swap()
    e.until(lambda: e.track()['state'] == 0, 30); compare(e.stop(), a, 'very loud WAV', 60)

def mixed(d):
    """A long MP3, which needs the read-ahead to go round, on a disc that has an audio track as well."""
    m = d + '/m'; os.mkdir(m); a, b = music(42, 8), music(6, 9); wav(d + '/a.wav', a); run('lame', '-b', '320', d + '/a.wav', m + '/long.mp3'); wav(m + '/bad.wav', b); disc(d, 'MIXED', m)
    iso = bytearray(open(d + '/MIXED.iso', 'rb').read()); i = iso.index('bad.wav'.encode('utf-16-be')) - 31; iso[i:i + 4] = struct.pack('<I', len(iso) // 2048 + 160)    # a file that can't be read, as it is on the audio track
    open(d + '/MIXED.iso', 'wb').write(iso); wav(d + '/b.wav', b); s = open(d + '/MIXED.cue').read(); open(d + '/MIXED.cue', 'w').write(s + 'FILE "b.wav" WAVE\n  TRACK 02 AUDIO\n    PREGAP 00:02:00\n    INDEX 01 00:00:00\n')
    e = Console(d, 'mixed', 'MIXED.cue'); e.swap(); e.until(lambda: e.track()['title'] == 'long', 40, 1); e.snap('after bad')
    e.until(lambda: e.track()['at'] > 40.4, 60, .3); e.press('start'); time.sleep(1); assert e.track()['state'] == 2; f = e.get('frames'); assert e.get('frames') > f; e.press('start')     # paused with everything decoded
    e.until(lambda: e.track()['title'] == 'Track 02', 10); e.snap('track'); e.until(lambda: e.track()['state'] == 0, 20)
    rec = e.stop(); compare(rec, decode(m + '/long.mp3')[:40 * RATE], 'long MP3', 45); compare(rec, b[:-RATE // 5], 'audio track', 60); print('   decoder too late: %d' % e.under); assert e.under == 0

if __name__ == '__main__':
    failed = []; lines = {}
    room = threading.Semaphore(max(2, os.cpu_count() * 3 // 4))     # with more emulators than that, they run slower than a console and miss buttons
    def go(f):
        d = '/tmp/' + f.__name__; os.mkdir(d)
        try:
            with room: f(d)
            r = 'ok'
        except Exception as x: failed.append(f.__name__); import traceback; r = 'FAILED ' + ''.join(traceback.format_exc()[-1500:])
        print(f.__name__ + ':', r, flush=True)
    todo = [f for f in (files, *([] if V else [cover, cover2, cover3, tim, visuals]), low, playlist, order, ordercd, audio, loud, mixed, flac, mp3, wave, skip, lid, bad) if not sys.argv[1:] or f.__name__ in sys.argv[1:]]
    ts = [threading.Thread(target=go, args=(f,)) for f in todo]; [(t.start(), time.sleep(.3)) for t in ts]; [t.join() for t in ts]; sys.exit(bool(failed))
