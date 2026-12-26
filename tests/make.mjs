// The page that makes music discs (docs/make), without a browser: node tests/make.mjs [folder for the disc]
// Needs ffmpeg with lame, python3 and bsdtar. The folder ends up with a disc that tests/make.sh plays in the emulator.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdirSync, mkdtempSync, openAsBlob, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { basename, join } from 'node:path';
import { Refused, isMusic, readSong, writeSong } from '../docs/make/songs.js';
import { fit, makeTim, shrink, timPixels, timSize } from '../docs/make/tim.js';
import { cue, fileName, folderName, layOut, LIMIT, placeSongs, playlist, writeBin } from '../docs/make/disc.js';
import { cut, onTv } from '../docs/make/text.js';

const D = mkdtempSync(join(tmpdir(), 'make-')), OUT = process.argv[2], at = n => join(D, n);
const run = (...a) => execFileSync(a[0], a.slice(1), { maxBuffer: 1 << 28, env: { ...process.env, LC_ALL: 'en_US.UTF-8' }, stdio: ['ignore', 'pipe', 'pipe'] });
const ff = (...a) => run('ffmpeg', '-v', 'error', '-y', ...a);
const open = async p => new File([await openAsBlob(p)], basename(p));
const tone = (hz, s = 5) => ['-f', 'lavfi', '-i', `sine=${hz}:duration=${s}:sample_rate=44100,aformat=channel_layouts=stereo`];
const sound = p => run('ffmpeg', '-v', 'error', '-i', p, '-map', '0:a', '-f', 'md5', '-').toString();
const tags = p => { const t = JSON.parse(run('ffprobe', '-v', 'quiet', '-of', 'json', '-show_format', p)).format.tags || {}; return Object.fromEntries(Object.entries(t).map(([k, v]) => [k.toLowerCase(), v])); };
const save = async (name, blob) => { writeFileSync(at(name), Buffer.from(await blob.arrayBuffer())); return at(name); };
const refused = (p, why) => assert.rejects(async () => readSong(typeof p === 'string' ? await open(at(p)) : p), e => e instanceof Refused && why.test(e.message) || assert.fail(`${p}: ${e}`));

// ---- text
assert.equal(onTv('Cafe\u0301 \u201cno\u201d \u2014 \u65e5\ud83d\ude00\u2026'), 'Caf\u00e9 "no" - ??.');
assert.equal(cut('ab\ud83d\ude00', 3), 'ab');

// ---- covers
assert.deepEqual([fit(1500, 1500), fit(1000, 500), fit(100, 101), fit(3000, 10), fit(1, 1)], [[144, 144], [144, 72], [100, 101], [144, 1], [2, 1]]);
const W = 600, H = 400, rgba = new Uint8ClampedArray(W * H * 4);
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) rgba.set([x * 255 / W, y * 255 / H, 128, 255], (y * W + x) * 4);
const [w, h] = fit(W, H), small = shrink(rgba, W, H, w, h), tim = makeTim(small, w, h);
assert.deepEqual([w, h, tim.length, timSize(tim)], [144, 96, 20 + 144 * 96 * 2, { w: 144, h: 96, usable: true }]);
{
  const p = timPixels(tim).data;
  for (const [x, y] of [[10, 10], [70, 50], [130, 90]]) for (let c = 0; c < 3; c++) {       // on average, dithering doesn't change the colour
    let is = 0, was = 0;
    for (let j = -4; j < 4; j++) for (let i = -4; i < 4; i++) is += p[((y + j) * w + x + i) * 4 + c], was += small[((y + j) * w + x + i) * 3 + c];
    assert.ok(Math.abs(is - was) / 64 < 3, `colour ${c} at ${x},${y}: ${is / 64} instead of ${was / 64}`);
  }
  assert.deepEqual(makeTim(small, w, h), tim);
  const white = makeTim(new Float32Array(12).fill(255), 2, 2), black = makeTim(new Float32Array(12), 2, 2);
  assert.deepEqual([...white.subarray(20)], Array(4).fill([255, 127]).flat()); assert.ok(black.subarray(20).every(v => !v));
  const palette = tim.slice(); palette[4] = 9; assert.equal(timSize(palette).usable, false); assert.equal(timSize(rgba), null);
}
writeFileSync(at('a.tim'), tim);

// ---- songs that play
ff(...tone(440), '-b:a', '320k', '-id3v2_version', '3', '-metadata', 'title=Old', '-metadata', 'artist=Jo\u00e3o', '-metadata', 'album=\u65e5\u672c', at('a.mp3'));
ff(...tone(550), '-q:a', '2', '-id3v2_version', '4', '-metadata', 'title=New', at('vbr.mp3'));
ff(...tone(660), '-ar', '22050', '-ac', '1', '-b:a', '64k', '-write_xing', '0', '-id3v2_version', '0', at('plain.mp3'));
ff(...tone(770), '-metadata', 'title=Come\u00e7o', '-metadata', 'artist=A', '-metadata', 'album=B', at('a.flac'));
ff(...tone(880), at('a.wav'));
writeFileSync(at('cover.jpg'), run('ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc=size=300x300', '-frames:v', '1', '-f', 'mjpeg', '-'));
ff('-i', at('a.mp3'), '-i', at('cover.jpg'), '-map', '0', '-map', '1', '-c', 'copy', '-id3v2_version', '4', at('cover.mp3'));
ff('-i', at('a.flac'), '-i', at('cover.jpg'), '-map', '0', '-map', '1', '-c', 'copy', '-disposition:v', 'attached_pic', at('cover.flac'));
const jpg = readFileSync(at('cover.jpg'));
for (const [name, want] of Object.entries({
  'a.mp3': { kind: 'mp3', title: 'Old', artist: 'Jo\u00e3o', album: '\u65e5\u672c', seconds: 5, format: 'MP3 320 kbps' }, 'vbr.mp3': { title: 'New', seconds: 5 }, 'plain.mp3': { title: 'plain', seconds: 5, format: 'MP3 64 kbps' },
  'a.flac': { kind: 'flac', title: 'Come\u00e7o', artist: 'A', album: 'B', seconds: 5 }, 'a.wav': { kind: 'wav', title: 'a', seconds: 5, format: 'WAV' } })) {
  const file = await open(at(name)), s = await readSong(file);
  for (const k in want) assert.equal(s[k], want[k], `${name}: ${k}`);
  assert.equal(s.picture, null);
  if (s.kind === 'wav') continue;
  const long = '\u00e9'.repeat(63);
  for (const [title, artist] of [['T\u00edtulo', 'AC/DC'], ['\u65e5\u672c\u8a9e \ud83d\ude00', long]]) {
    const p = await save('new-' + name, writeSong(file, { ...s, title, artist, album: 'X' }, tim)), t = tags(p), again = await readSong(await open(p));
    assert.deepEqual([t.title, t.artist, t.album], [title, artist, 'X'], name);
    assert.deepEqual([again.title, again.artist, again.album, again.seconds, again.format], [title, artist, 'X', s.seconds, s.format], name);
    assert.deepEqual(Buffer.from(again.picture), Buffer.from(tim));
    assert.equal(sound(p), sound(at(name)), `${name}: the sound changed`);
  }
}
for (const name of ['cover.mp3', 'cover.flac']) assert.ok(jpg.equals((await readSong(await open(at(name)))).picture), name);

// ---- tags as other programs write them
const safe = n => [21, 14, 7, 0].map(s => n >> s & 127), be = n => [n >> 24, n >> 16, n >> 8, n].map(v => v & 255), str = s => [...Buffer.from(s, 'latin1')];
const mp3 = [...readFileSync(at('plain.mp3'))], id3 = (version, flags, body) => new File([Uint8Array.from([...str('ID3'), version, 0, flags, ...safe(body.length), ...body, ...mp3])], 'x.mp3');
const f3 = (id, d, size = be) => [...str(id), ...size(d.length), 0, 0, ...d], f2 = (id, d) => [...str(id), ...be(d.length).slice(1), ...d];
const ffs = [255, 0xd8, 255, 0xe0, 255, 0, 1, 2], stuffed = b => b.flatMap((v, i) => v === 255 && (b[i + 1] === 0 || b[i + 1] >= 0xe0) ? [255, 0] : [v]);
const wide = s => [255, 254, ...Buffer.from(s, 'utf16le')], big = Array(300).fill(97);
for (const [what, file] of Object.entries({
  '2.2': id3(2, 0, [...f2('TT2', [0, ...str('One')]), ...f2('TP1', [1, ...wide('Two')]), ...f2('PIC', [0, ...str('JPG'), 3, 0, ...ffs])]),
  '2.3, back cover first': id3(3, 0, [...f3('TIT2', [1, ...wide('One'), 0, 0]), ...f3('APIC', [0, ...str('image/png\0'), 4, 0, 9, 9]), ...f3('APIC', [1, ...str('image/jpeg\0'), 3, ...wide('hi'), 0, 0, ...ffs]), ...f3('TPE1', [0, ...str('Two')]), 0, 0, 0, 0]),
  '2.3 unsynchronised': id3(3, 128, stuffed([...f3('TIT2', [0, ...str('One')]), ...f3('APIC', [0, ...str('image/jpeg\0'), 3, 0, ...ffs]), ...f3('TPE1', [0, ...str('Two')])])),
  '2.4 with the lengths of 2.3': id3(4, 0, [...f3('TXXX', [0, ...big]), ...f3('TIT2', [3, ...str('One')]), ...f3('APIC', [0, ...str('image/jpeg\0'), 3, 0, ...ffs]), ...f3('TPE1', [3, ...str('Two')])]),
  '2.4 extended header': id3(4, 64, [...safe(6), 1, 0, ...f3('TIT2', [3, ...str('One')], safe), ...f3('APIC', [0, ...str('image/jpeg\0'), 3, 0, ...ffs], safe), ...f3('TPE1', [3, ...str('Two')], safe)]) })) {
  const s = await readSong(file); assert.deepEqual([s.title, s.artist, [...s.picture]], ['One', 'Two', ffs], what);
}
{
  const v1 = Buffer.alloc(128); v1.write('TAG'); v1.write('Late title', 3); v1.write('Someone', 33);
  const s = await readSong(new File([Uint8Array.from(mp3), v1], 'x.mp3')); assert.deepEqual([s.title, s.artist], ['Late title', 'Someone']);
  const broken = id3(3, 0, [...f3('TIT2', [0, ...str('One')]), ...str('APIC'), 127, 255, 255, 255, 0, 0, 1]); assert.equal((await readSong(broken)).title, 'One');
}

for (const [name, title] of [['01 - So Far Away', 'So Far Away'], ['3. X', 'X'], ['07 Song', 'Song'], ['50 Ways', '50 Ways'], ['1979', '1979'], ['01', '01']]) assert.equal((await readSong(new File([Uint8Array.from(mp3)], name + '.mp3'))).title, title);

// ---- files that don't play, and why
ff(...tone(440), '-sample_fmt', 's32', '-bits_per_raw_sample', '24', at('24.flac')); ff(...tone(440), '-ar', '96000', at('96.flac')); ff(...tone(440), '-ac', '6', at('6.flac'));
ff(...tone(440), '-c:a', 'pcm_s24le', at('24.wav')); ff(...tone(440), '-c:a', 'pcm_f32le', at('32.wav')); ff(...tone(440), '-c:a', 'adpcm_ms', at('ms.wav')); ff(...tone(440), at('a.m4a')); ff(...tone(440), '-c:a', 'pcm_s16be', at('a.aiff'));
await refused('24.flac', /24-bit FLAC.*16-bit/); await refused('96.flac', /24-bit|96 kHz/); await refused('6.flac', /6 channels/); await refused('24.wav', /24-bit WAV/); await refused('32.wav', /32-bit WAV/); await refused('ms.wav', /Compressed/);
await refused('a.m4a', /M4A.*plays FLAC, MP3 and WAV/); await refused('a.aiff', /AIFF/); await refused(new File([], 'a.mp3'), /empty/); await refused(new File([Buffer.alloc(9999, 'text ')], 'a.mp3'), /Not a playable MP3/);
await refused(new File([readFileSync(at('a.m4a'))], 'liar.mp3'), /M4A/); await refused(new File([readFileSync(at('a.flac')).subarray(0, 60)], 'cut.flac'), /Damaged/); await refused(new File(['hello'], 'notes.txt'), /Not a music file/);
assert.ok(isMusic('A.FLAC') && isMusic('x.ogg') && !isMusic('cover.jpg') && !isMusic('.DS_Store'));

// ---- names
const song = (folder, title, ext = '.mp3') => ({ folder, title, ext, seconds: 5 }), paths = l => placeSongs(l).map(p => [...p.dirs, p.name].join('/'));
assert.deepEqual(paths([song('', 'So: Far? Away'), song('Brothers in Arms', 'x'.repeat(50), '.flac'), song('brothers in arms', 'B'), song('', '...')]),
  ['01 - So_ Far_ Away.mp3', `Brothers in Arms/01 - ${'x'.repeat(31)}.flac`, 'Brothers in Arms/02 - B.mp3', '02 -.mp3']);
assert.deepEqual(paths([song('\u65e5', 'a'), song('\u672c', 'b'), song('A/B', 'c'), song('A_B', 'd'), song('AxB', 'e'), song('.5: The Gray Chapter', 'f')]),
  ['\u65e5/01 - a.mp3', '\u672c (2)/01 - b.mp3', 'A/B/01 - c.mp3', 'A_B/01 - d.mp3', 'AxB (2)/01 - e.mp3', '_5_ The Gray Chapter/01 - f.mp3']);     // disctwo couldn't tell them apart
assert.equal(folderName('//Rock\\ Dire Straits /../'), 'Rock/Dire Straits/_');
assert.equal(paths(Array.from({ length: 1000 }, () => song('', 'y'.repeat(63))))[999], `1000 - ${'y'.repeat(29)}.mp3`);
assert.equal(fileName('S\u00e3o/Paulo "mix"'), 'SaoPaulo mix'); assert.equal(fileName('\u65e5'), 'music');

// ---- a disc
const songs = [], add = async (name, folder, more = {}, cover = null) => {
  const file = await open(at(name)), s = { ...await readSong(file), folder, ...more }; songs.push({ ...s, blob: writeSong(file, s, cover) });
};
await add('a.wav', '', { title: 'Wave' });
await add('a.flac', 'Brothers in Arms', { title: 'So Far Away', artist: 'Dire Straits', album: 'Brothers in Arms' }, tim);
await add('a.mp3', 'Rock/\u00c1lbum', { title: 'Can\u00e7\u00e3o', artist: 'Jo\u00e3o', album: 'Disco' }, tim);
await add('vbr.mp3', 'Brothers in Arms', { title: 'Money For Nothing', artist: 'Dire Straits', album: 'Brothers in Arms' });
for (let i = 0; i < 90; i++) await add('plain.mp3', 'Many', { title: `A song with quite a long name, number ${i}` });        // its folder needs several sectors
const places = placeSongs(songs), list = playlist(songs, places);
assert.equal(list.split('\r\n').slice(0, 5).join('|'), '#EXTM3U|#EXTINF:5,01 - Wave|01 - Wave.wav|#EXTINF:5,02 - So Far Away|Brothers in Arms/01 - So Far Away.flac');
const disc = layOut([{ dirs: [], name: 'playlist.m3u', blob: new Blob([list]) }, ...songs.map((s, i) => ({ ...places[i], blob: s.blob }))], 'Road trip \u00e9'), pieces = [];
let progress = 0;
await writeBin(disc, async p => { pieces.push(Buffer.from(p)); }, p => { assert.ok(p >= progress); progress = p; });
const bin = Buffer.concat(pieces); assert.equal(progress, 1); assert.equal(bin.length, disc.total * 2352); assert.equal(disc.total, disc.used + 8192);

const iso = Buffer.alloc(disc.total * 2048);
for (let i = 0; i < disc.total; i++) bin.copy(iso, i * 2048, i * 2352 + 16, i * 2352 + 2064);
writeFileSync(at('d.iso'), iso); writeFileSync(at('d.bin'), bin.subarray(0, 300 * 2352));
const listed = (...o) => run('bsdtar', ...o, '-tf', at('d.iso')).toString().trim().split('\n').filter((f, _, all) => f !== '.' && !all.some(g => g.startsWith(f + '/'))).map(f => f.normalize('NFC')).sort();
assert.deepEqual(listed(), ['playlist.m3u', ...places.map(p => [...p.dirs, p.name].join('/'))].sort());
const old = listed('--options', 'iso9660:!joliet'); assert.equal(new Set(old).size, songs.length + 1); assert.ok(old.includes('PLAYLIST.M3U') && old.every(f => f.split('/').every(p => /^[A-Z0-9_]{1,8}(\.[A-Z0-9_]{1,3})?$/.test(p))), old.join());
mkdirSync(at('x')); run('bsdtar', '-xf', at('d.iso'), '-C', at('x'));
for (const [i, s] of songs.entries()) assert.ok(Buffer.from(await s.blob.arrayBuffer()).equals(readFileSync(join(at('x'), ...places[i].dirs, places[i].name))), places[i].name);
// The checksums against those of the boot disc, whose sectors real consoles read. They are the same sums, only over other bytes: see `body`.
run('python3', '-c', `
import re, struct, sys
src = open('tools/mkboot.py').read(); env = {}; exec('import functools, struct\\n' + src[src.index('edc_table = []'):src.index('@functools')], env)
d = open(sys.argv[1], 'rb').read()
for n in range(len(d) // 2352):
    want = d[n * 2352:][:2352]; t = n + 150
    s = bytearray(b'\\0' + b'\\xff' * 10 + b'\\0' + bytes(int(str(v), 16) for v in (t // 4500, t // 75 % 60, t % 75)) + b'\\1' + want[16:2064]); edc = 0
    for v in s: edc = edc >> 8 ^ env['edc_table'][(edc ^ v) & 255]
    s += struct.pack('<I', edc) + bytes(284); env['parity'](s, 86, 24, 2, 86, 2076); env['parity'](s, 52, 43, 86, 88, 2248)
    assert s == want, n
`, at('d.bin'));

// ---- a full one: Blobs that only claim their size
const huge = n => ({ dirs: [], name: `${n}.wav`, blob: { size: n * 2048 } });
assert.equal(layOut([huge(LIMIT - 200)], '').total, LIMIT - 200 + 25 + 150); assert.ok(layOut([huge(LIMIT)], '').total > LIMIT);

if (OUT) {
  mkdirSync(OUT, { recursive: true }); writeFileSync(join(OUT, 'made.bin'), bin); writeFileSync(join(OUT, 'made.cue'), cue('made')); writeFileSync(join(OUT, 'a.tim'), tim);
}
rmSync(D, { recursive: true });
console.log('ok');
