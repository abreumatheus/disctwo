// Reads songs, says what is wrong with those that disctwo can't play, and writes copies with new tags. The sound is never changed.
// What can be played is decided by src/player/player.cpp.

export class Refused extends Error {}

const bytes = async (file, at, n) => new Uint8Array(await file.slice(at, at + n).arrayBuffer());
const be32 = (p, i) => (p[i] << 24 | p[i + 1] << 16 | p[i + 2] << 8 | p[i + 3]) >>> 0;
const be24 = (p, i) => p[i] << 16 | p[i + 1] << 8 | p[i + 2];
const le32 = (p, i) => (p[i + 3] << 24 | p[i + 2] << 16 | p[i + 1] << 8 | p[i]) >>> 0;
const le16 = (p, i) => p[i] | p[i + 1] << 8;
const sync32 = (p, i) => (p[i] & 127) << 21 | (p[i + 1] & 127) << 14 | (p[i + 2] & 127) << 7 | (p[i + 3] & 127);
const ascii = (p, i, n) => String.fromCharCode(...p.subarray(i, i + n));
const khz = r => `${r / 1000} kHz`;
export const TAG = 63;          // characters of a title, artist or album that the player keeps

// Returns { kind, ext, seconds, format, title, artist, album, picture, start, end, info }. The sound is what is between start and end.
export async function readSong(file) {
  if (!file.size) throw new Refused('The file is empty.');
  const head = await bytes(file, 0, 12);
  const id3 = await readId3(file);
  const magic = await bytes(file, id3.end, 4);
  const s = { title: '', artist: '', album: '', picture: null };
  if (ascii(head, 0, 4) === 'RIFF' && ascii(head, 8, 4) === 'WAVE') await readWav(file, s);
  else if (ascii(magic, 0, 4) === 'fLaC') await readFlac(file, id3.end, s);
  else {
    const other = otherKind(head, file.name);
    if (other) throw new Refused(`${other}. disctwo plays FLAC, MP3 and WAV.`);
    await readMp3(file, id3.end, s);
    if (!id3.title) await readId3v1(file, id3);
  }
  for (const k of ['title', 'artist', 'album', 'picture']) if (s.kind !== 'wav') s[k] ||= id3[k];
  for (const k of ['title', 'artist', 'album']) s[k] = (s[k] || '').normalize('NFC').trim().slice(0, TAG);
  s.title ||= nameOnly(file.name);
  return s;
}

// The title of a song without tags: its file name, without the track number, as it gets a new one
const nameOnly = name => name.replace(/\.[^.]*$/, '').replace(/^(\d{1,3}\s*[-._)]\s*|0\d\s+)(?=\S)/, '').normalize('NFC').slice(0, TAG);

const OTHER = { m4a: 'M4A file', m4b: 'M4B file', mp4: 'MP4 file', aac: 'AAC file', ogg: 'OGG file', oga: 'OGG file', opus: 'Opus file', wma: 'WMA file', aif: 'AIFF file', aiff: 'AIFF file',
  ape: 'APE file', wv: 'WavPack file', dsf: 'DSD file', dff: 'DSD file', mpc: 'Musepack file', alac: 'ALAC file', mka: 'MKA file', ac3: 'AC3 file', dts: 'DTS file', mp2: 'MP2 file' };
const extension = name => (/\.([^.]+)$/.exec(name)?.[1] || '').toLowerCase();
export const isMusic = name => ['mp3', 'flac', 'fla', 'wav'].includes(extension(name)) || extension(name) in OTHER;
function otherKind(p, name) {
  if (ascii(p, 4, 4) === 'ftyp') return OTHER.m4a;
  if (ascii(p, 0, 4) === 'OggS') return OTHER.ogg;
  if (ascii(p, 0, 4) === 'FORM') return OTHER.aiff;
  const ext = extension(name);
  return ext === 'mp3' ? '' : OTHER[ext] || (ext === 'flac' || ext === 'fla' || ext === 'wav' ? 'Damaged file' : 'Not a music file');
}

// ---- MP3
const RATES = [44100, 48000, 32000], KBPS = [[0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160], [0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320]];
function frameAt(p, i) {
  if (p[i] !== 0xff || (p[i + 1] & 0xe6) !== 0xe2 || (p[i + 1] & 0x18) === 8 || !((p[i + 2] >> 4) % 15) || (p[i + 2] & 12) === 12) return null;
  const mpeg1 = (p[i + 1] & 8) > 0, rate = RATES[p[i + 2] >> 2 & 3] >> (mpeg1 ? 0 : p[i + 1] & 16 ? 1 : 2);
  const kbps = KBPS[+mpeg1][p[i + 2] >> 4], samples = mpeg1 ? 1152 : 576;
  return { mpeg1, rate, kbps, samples, mono: p[i + 3] >> 6 === 3, size: Math.floor(samples * 125 * kbps / rate) + (p[i + 2] >> 1 & 1) };
}
async function readMp3(file, from, s) {
  const p = await bytes(file, from, 65536 + 2 * 1500);
  let at = 0, f;
  // A real frame is followed by another one of the same kind.
  for (; at < 65536 && at + 4 <= p.length; at++) {
    if (!(f = frameAt(p, at))) continue;
    const next = at + f.size, g = next + 4 <= p.length && frameAt(p, next);
    if (g ? g.rate === f.rate && g.mpeg1 === f.mpeg1 : from + next === file.size) break;
    f = null;
  }
  if (!f) throw new Refused("Not a playable MP3 file.");
  let audio = from + at, kbps = f.kbps, count = 0;
  let i = at + 4 + (f.mpeg1 ? f.mono ? 17 : 32 : f.mono ? 9 : 17);
  const mark = ascii(p, i, 4), vbr = mark === 'Xing';
  if (vbr || mark === 'Info') {
    const has = p[i + 7];
    i += 8;
    if (has & 1) count = be32(p, i) * f.samples, i += 4;
    i += (has & 2 ? 4 : 0) + (has & 4 ? 100 : 0) + (has & 8 ? 4 : 0);
    const before = p[i + 21] << 4 | p[i + 22] >> 4, after = (p[i + 22] & 15) << 8 | p[i + 23];
    if (count > before + after && p[i] === 0x4c) count -= before + after;
    audio += f.size;
    const next = frameAt(p, at + f.size);
    if (!vbr && next) kbps = next.kbps;
    if (count && vbr) kbps = Math.floor((file.size - audio) / (Math.floor(count / Math.floor(f.rate / 100)) + 1) * 8 / 10);
  }
  Object.assign(s, { kind: 'mp3', ext: '.mp3', start: from + at, end: file.size, format: `MP3 ${kbps} kbps`,
    seconds: Math.floor(count ? count / f.rate : (file.size - audio) / (kbps * 125)) });
}

// ---- FLAC
async function readFlac(file, from, s) {
  let at = from + 4, front = false;
  for (let last = false; !last;) {
    const h = await bytes(file, at, 4);
    if (h.length < 4) throw new Refused('Damaged FLAC file.');
    const type = h[0] & 127, n = be24(h, 1);
    last = h[0] > 127, at += 4;
    if (at + n > file.size) throw new Refused('Damaged FLAC file.');
    if (type === 0 && n === 34) s.info = await bytes(file, at, n);
    if (type === 4) readComments(await bytes(file, at, n), s);
    if (type === 6 && !front) {
      const p = await bytes(file, at, n), mime = be32(p, 4), text = be32(p, 8 + mime), i = 12 + mime + text + 16, size = be32(p, i);
      const data = p.slice(i + 4, i + 4 + size);
      if (data.length && ascii(p, 8, mime) !== '-->' && (!s.picture || be32(p, 0) === 3)) s.picture = data, front = be32(p, 0) === 3;
    }
    at += n;
  }
  const q = s.info;
  if (!q) throw new Refused('Damaged FLAC file.');
  const rate = q[10] << 12 | q[11] << 4 | q[12] >> 4, channels = (q[12] >> 1 & 7) + 1, bits = ((q[12] & 1) << 4 | q[13] >> 4) + 1;
  if (bits !== 16) throw new Refused(`${bits}-bit FLAC. disctwo plays 16-bit.`);
  if (channels > 2) throw new Refused(`FLAC with ${channels} channels. disctwo plays mono and stereo.`);
  if (rate < 8000 || rate > 48000) throw new Refused(`${khz(rate)} FLAC. disctwo plays 8 to 48 kHz.`);
  if ((q[2] << 8 | q[3]) > 4608) throw new Refused('FLAC with blocks over 4608 samples. Save it again with normal settings.');
  const samples = (q[13] & 15) * 2 ** 32 + be32(q, 14), seconds = Math.floor(samples / rate);
  Object.assign(s, { kind: 'flac', ext: '.flac', start: at, end: file.size, seconds, format: `FLAC ${seconds ? Math.floor((file.size - at) / seconds / 125) : 0} kbps` });
}
function readComments(p, s) {
  const text = new TextDecoder(), found = {};
  let at = 4 + le32(p, 0);
  for (let left = le32(p, at), i = at + 4; left-- && i + 4 <= p.length;) {
    const n = le32(p, i), line = text.decode(p.subarray(i + 4, i + 4 + n)), eq = line.indexOf('=');
    i += 4 + n;
    if (eq > 0) (found[line.slice(0, eq).toUpperCase()] ||= []).push(line.slice(eq + 1));
  }
  for (const k of ['title', 'artist', 'album']) s[k] = (found[k.toUpperCase()] || []).join(' / ');
}

// ---- WAV
async function readWav(file, s) {
  let rate = 0, channels = 0;
  for (let at = 12; ;) {
    const h = await bytes(file, at, 8);
    if (h.length < 8) throw new Refused('Damaged WAV file.');
    const id = ascii(h, 0, 4), n = le32(h, 4);
    at += 8;
    if (id === 'fmt ') {
      const p = await bytes(file, at, 16), kind = le16(p, 0), bits = le16(p, 14);
      channels = le16(p, 2), rate = le32(p, 4);
      if ((kind !== 1 && kind !== 0xfffe) || bits !== 16) throw new Refused(kind === 1 || kind === 0xfffe || kind === 3 ? `${bits}-bit WAV. disctwo plays 16-bit.` : 'Compressed WAV. disctwo plays 16-bit PCM.');
      if (channels < 1 || channels > 2) throw new Refused(`WAV with ${channels} channels. disctwo plays mono and stereo.`);
      if (rate < 8000 || rate > 48000) throw new Refused(`${khz(rate)} WAV. disctwo plays 8 to 48 kHz.`);
    }
    if (id === 'data' && channels) {
      const size = Math.min(n, file.size - at);
      return Object.assign(s, { kind: 'wav', ext: '.wav', start: 0, end: file.size, seconds: Math.floor(size / (2 * channels * rate)), format: 'WAV' });
    }
    at += n + (n & 1);
  }
}

// ---- ID3
const TEXT = [new TextDecoder('windows-1252'), null, new TextDecoder('utf-16be'), new TextDecoder()];
function decode(kind, p) {
  if (kind === 1) return new TextDecoder(p[0] === 0xfe && p[1] === 0xff ? 'utf-16be' : 'utf-16le').decode(p);
  return (TEXT[kind] || TEXT[0]).decode(p);
}
function unsync(p) {
  const out = new Uint8Array(p.length);
  let n = 0;
  for (let i = 0; i < p.length; i++) { out[n++] = p[i]; if (p[i] === 255 && p[i + 1] === 0) i++; }
  return out.slice(0, n);
}
const FIELDS = { TIT2: 'title', TT2: 'title', TPE1: 'artist', TP1: 'artist', TALB: 'album', TAL: 'album' };

// All tags at the start of the file; `end` is where they end. The first one counts.
async function readId3(file) {
  const s = { end: 0, title: '', artist: '', album: '', picture: null };
  for (let front = false; ;) {
    const h = await bytes(file, s.end, 10);
    if (h.length < 10 || ascii(h, 0, 3) !== 'ID3' || h[3] === 255) return s;
    const version = h[3], from = s.end + 10, size = sync32(h, 6);
    s.end = Math.min(file.size, from + size + (h[5] & 16 ? 10 : 0));
    let p = await bytes(file, from, size);
    if (version < 4 && h[5] & 128) p = unsync(p);
    let at = 0;
    if (h[5] & 64 && version > 2) at = version === 4 ? sync32(p, 0) : 4 + be32(p, 0);
    const idLength = version === 2 ? 3 : 4, head = version === 2 ? 6 : 10;
    const isId = i => i >= p.length || p[i] === 0 || /^[A-Z0-9]+$/.test(ascii(p, i, idLength));
    while (at + head < p.length && p[at] >= 65 && isId(at)) {
      const id = ascii(p, at, idLength), flags = version === 2 ? 0 : p[at + 9];
      let n = version === 2 ? be24(p, at + 3) : version === 4 ? sync32(p, at + 4) : be32(p, at + 4);
      // Some programs write version 4 with the lengths of version 3.
      if (version === 4 && n > 127 && !isId(at + head + n) && isId(at + head + be32(p, at + 4))) n = be32(p, at + 4);
      let d = p.subarray(at + head, at + head + n);
      at += head + n;
      if (version === 4 ? flags & 12 : flags & 0xc0) continue;            // compressed or encrypted
      if (version === 4) {
        if (flags & 64) d = d.subarray(1);
        if (flags & 1) d = d.subarray(4);
        if (flags & 2) d = unsync(d);
      } else if (flags & 32) d = d.subarray(1);
      if (FIELDS[id] && d.length > 1) s[FIELDS[id]] ||= decode(d[0], d.subarray(1)).replace(/^\ufeff/, '').replace(/\0+$/, '').split('\0').join(' / ');
      if ((id === 'APIC' || id === 'PIC') && !front) {
        let i = 1;
        if (id === 'PIC') i = 4; else { while (d[i]) i++; i++; }
        const link = ascii(d, 1, 3) === '-->', type = d[i++], wide = d[0] === 1 || d[0] === 2;
        if (wide) { while (i + 1 < d.length && (d[i] || d[i + 1])) i += 2; i += 2; } else { while (d[i]) i++; i++; }
        if (!link && i < d.length && (!s.picture || type === 3)) s.picture = d.slice(i), front = type === 3;
      }
    }
  }
}
async function readId3v1(file, s) {
  const p = await bytes(file, Math.max(0, file.size - 128), 128);
  if (ascii(p, 0, 3) !== 'TAG') return;
  const field = i => decode(0, p.subarray(i, i + 30)).replace(/\0.*$/s, '').trim();
  s.title ||= field(3), s.artist ||= field(33), s.album ||= field(63);
}

// ---- writing
const join = parts => {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let at = 0;
  for (const p of parts) out.set(p, at), at += p.length;
  return out;
};
const number = (n, size = 4) => Uint8Array.from({ length: size }, (_, i) => n >>> 8 * (size - 1 - i));
const little = n => number(n).reverse();
const latin = s => Uint8Array.from(s, c => c.charCodeAt(0));

function id3Text(s) {
  if (/^[\x20-\x7e\xa0-\xff]*$/.test(s)) return join([[0], latin(s)]);
  const out = new Uint8Array(3 + 2 * s.length);
  out.set([1, 0xff, 0xfe]);
  for (let i = 0; i < s.length; i++) out[3 + 2 * i] = s.charCodeAt(i), out[4 + 2 * i] = s.charCodeAt(i) >> 8;
  return out;
}
function id3Tag({ title, artist, album }, tim) {
  const frame = (id, d) => join([latin(id), number(d.length), [0, 0], d]);
  const body = join([...[['TIT2', title], ['TPE1', artist], ['TALB', album]].filter(f => f[1]).map(([id, s]) => frame(id, id3Text(s))),
    ...(tim ? [frame('APIC', join([latin('\0image/tim\0\x03\0'), tim]))] : [])]);
  const n = body.length;
  return n ? join([latin('ID3'), [3, 0, 0, n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127], body]) : body;
}
function flacHead({ title, artist, album }, info, tim) {
  const text = s => { const d = new TextEncoder().encode(s); return join([little(d.length), d]); };
  const lines = [['TITLE', title], ['ARTIST', artist], ['ALBUM', album]].filter(f => f[1]).map(([k, v]) => text(`${k}=${v}`));
  const blocks = [[0, info], [4, join([text('disctwo'), little(lines.length), ...lines])]];
  if (tim) {
    const mime = latin('image/tim');
    blocks.push([6, join([number(3), number(mime.length), mime, number(0), number(tim[16] | tim[17] << 8), number(tim[18] | tim[19] << 8), number(16), number(0), number(tim.length), tim])]);
  }
  return join([latin('fLaC'), ...blocks.flatMap(([type, d], i) => [[type | (i === blocks.length - 1 ? 128 : 0)], number(d.length, 3), d])]);
}

// The song with these tags and this cover, as a Blob: the sound stays in the file until someone reads it.
export function writeSong(file, s, tim) {
  const sound = file.slice(s.start, s.end);
  if (s.kind === 'wav') return sound;
  return new Blob([s.kind === 'mp3' ? id3Tag(s, tim) : flacHead(s, s.info, tim), sound]);
}
