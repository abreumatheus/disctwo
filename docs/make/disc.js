// Turns songs into a disc: names, playlist.m3u, the file system (ISO 9660 with Joliet), and the sectors of a .bin file.
import { cut, onTv } from './text.js';

export const LIMIT = 700 * 512;             // sectors of 2048 bytes: 700 MB
export const MAX_SONGS = 1000;              // of a list in src/player/catalog.hh
const DEEP = 7;                             // folders in folders, as ISO 9660 allows

// ---- names
// What Joliet doesn't allow becomes "_". disctwo hides names with a dot in front, and Windows drops one at the end.
const clean = (s, n) => cut(s.normalize('NFC').replace(/[\x00-\x1f*/:;?\\\x7f-\x9f]|[\ud800-\udbff][\udc00-\udfff]/g, '_').trim().replace(/^\./, '_'), n).replace(/[. ]+$/, '');

// Does disctwo take one name for the other? See same() in src/player/catalog.cpp.
function same(disc, want) {
  const a = onTv(disc).toLowerCase(), b = onTv(want).toLowerCase();
  for (let i = 0; ; i++) {
    if (i >= a.length) return i >= b.length || i >= 57;
    if (i >= b.length || (a[i] !== '_' && a[i] !== b[i])) return false;
  }
}

export const folderParts = folder => folder.split(/[/\\]/).map(s => clean(s, 57)).filter(Boolean).slice(0, DEEP);
export const folderName = folder => folderParts(folder).join('/');

// Where each song goes: a list of { dirs, name }. The number is its place in the folder, as disctwo sorts folders by name.
export function placeSongs(songs) {
  const root = { kids: [], count: 0, dirs: [] };
  const homes = songs.map(s => {
    let at = root;
    for (const part of folderParts(s.folder)) {
      let kid = at.kids.find(k => k.asked === part.toLowerCase());
      if (!kid) {
        let name = part;
        for (let n = 2; at.kids.some(k => same(k.name, name) || same(name, k.name)); n++) name = `${cut(part, 50).trim()} (${n})`;
        at.kids.push(kid = { asked: part.toLowerCase(), name, kids: [], count: 0, dirs: [...at.dirs, name] });
      }
      at = kid;
    }
    return { home: at, number: ++at.count };
  });
  return songs.map((s, i) => {
    const { home, number } = homes[i], digits = Math.max(2, String(home.count).length);
    return { dirs: home.dirs, name: clean(`${String(number).padStart(digits, '0')} - ${s.title}`, 36) + s.ext };
  });
}

// How a song is called in the playlist: its place in the whole list, and its title.
export const listName = (i, count, title) => `${String(i + 1).padStart(Math.max(2, String(count).length), '0')} - ${title}`;
export const playlist = (songs, places) => ['#EXTM3U', ...songs.flatMap((s, i) =>
  [`#EXTINF:${s.seconds},${listName(i, songs.length, s.title)}`, [...places[i].dirs, places[i].name].join('/')]), ''].join('\r\n');

export const fileName = disc => disc.normalize('NFD').replace(/[^A-Za-z0-9 _-]/g, '').trim() || 'music';

// ---- file system
const SECTOR = 2048, sectors = n => Math.ceil(n / SECTOR);
const both = (v, at, n) => (v.setUint32(at, n, true), v.setUint32(at + 4, n));
const both16 = (v, at, n) => (v.setUint16(at, n, true), v.setUint16(at + 2, n));
const ascii = s => Uint8Array.from(s, c => c.charCodeAt(0));
const utf16 = s => Uint8Array.from({ length: s.length * 2 }, (_, i) => s.charCodeAt(i >> 1) >> (i & 1 ? 0 : 8));
const less = (a, b) => { for (let i = 0; i < a.length && i < b.length; i++) if (a[i] !== b[i]) return a[i] - b[i]; return a.length - b.length; };

// Old systems see 8 letters and 3 for the kind of file, all different.
function shorten(kids) {
  const used = new Set();
  for (const k of kids) {
    const dot = k.kids ? -1 : k.name.lastIndexOf('.'), safe = s => s.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toUpperCase().replace(/[^A-Z0-9]+/g, '_');
    const base = safe(dot < 0 ? k.name : k.name.slice(0, dot)) || '_', ext = dot < 0 ? '' : '.' + safe(k.name.slice(dot + 1)).slice(0, 3);
    let name = base.slice(0, 8);
    for (let n = 1; used.has(name + ext); n++) name = base.slice(0, 8 - String(n).length) + n;
    used.add(name + ext);
    k.iso = ascii(name + ext + (k.kids ? '' : ';1'));
    k.joliet = utf16(k.name + (k.kids ? '' : ';1'));
  }
}

// files: [{ dirs, name, blob }], which end up on the disc in this order. Returns { head, files: [{ lba, blob }], used, total }:
// `head` is everything in front of the first file, `total` includes empty sectors at the end. Both of the last are in sectors.
export function layOut(files, label, date = new Date()) {
  const root = { name: '', kids: [], parent: null, iso: new Uint8Array(1), joliet: new Uint8Array(1) }, all = [root];
  root.parent = root;
  const list = files.map(({ dirs, name, blob }) => {
    let at = root;
    for (const d of dirs) {
      let kid = at.kids.find(k => k.kids && k.name === d);
      if (!kid) at.kids.push(kid = { name: d, kids: [], parent: at });
      at = kid;
    }
    const f = { name, blob, size: blob.size };
    at.kids.push(f);
    return f;
  });
  for (let i = 0; i < all.length; i++) shorten(all[i].kids), all.push(...all[i].kids.filter(k => k.kids));

  // Two sets of folders, one with short and one with full names, that lead to the same files
  const views = ['iso', 'joliet'].map(key => {
    const sorted = d => [...d.kids].sort((a, b) => less(a[key], b[key]));
    const dirs = [root];                    // level by level, each in the order of its parents: what a path table wants
    for (let i = 0; i < dirs.length; i++) dirs.push(...sorted(dirs[i]).filter(k => k.kids));
    const length = n => 33 + n + (n + 1) % 2;
    const size = d => {
      let at = 68;
      for (const k of d.kids) { const n = length(k[key].length); if (at % SECTOR + n > SECTOR) at = sectors(at) * SECTOR; at += n; }
      return sectors(at) * SECTOR;
    };
    return { key, sorted, dirs, length, lba: new Map(), sizes: new Map(dirs.map(d => [d, size({ kids: sorted(d) })])), table: dirs.reduce((n, d) => n + 8 + d[key].length + d[key].length % 2, 0) };
  });
  let next = 19;
  for (const v of views) v.little = next, v.big = next += sectors(v.table), next += sectors(v.table);
  for (const v of views) for (const d of v.dirs) v.lba.set(d, next), next += v.sizes.get(d) / SECTOR;
  const head = new Uint8Array(next * SECTOR), view = new DataView(head.buffer);
  for (const f of list) f.lba = f.size ? next : 0, next += sectors(f.size);
  const used = next, total = used + (used + 8192 <= LIMIT ? 8192 : 150);         // the laser can run past the end

  const stamp = [date.getFullYear() - 1900, date.getMonth() + 1, date.getDate(), date.getHours(), date.getMinutes(), date.getSeconds(), -Math.round(date.getTimezoneOffset() / 15)];
  const record = (at, name, lba, size, folder) => {
    head[at] = 33 + name.length + (name.length + 1) % 2;
    both(view, at + 2, lba), both(view, at + 10, size), head.set(stamp, at + 18);
    head[at + 25] = folder ? 2 : 0, both16(view, at + 28, 1), head[at + 32] = name.length, head.set(name, at + 33);
    return at + head[at];
  };
  views.forEach((v, i) => {
    const joliet = v.key === 'joliet', o = (16 + i) * SECTOR;
    const text = (at, n, s) => {
      const p = joliet ? utf16(s.slice(0, n >> 1).padEnd(n >> 1)) : ascii(s.slice(0, n).padEnd(n));
      head.set(p, o + at);
    };
    const name = joliet ? cut(label, 16) : label.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toUpperCase().replace(/[^A-Z0-9_]/g, '_');
    head.set([joliet ? 2 : 1, ...ascii('CD001'), 1], o);
    text(8, 32, ''), text(40, 32, name);
    both(view, o + 80, total);
    if (joliet) head.set(ascii('%/E'), o + 88);
    both16(view, o + 120, 1), both16(view, o + 124, 1), both16(view, o + 128, SECTOR), both(view, o + 132, v.table);
    view.setUint32(o + 140, v.little, true), view.setUint32(o + 148, v.big);
    record(o + 156, new Uint8Array(1), v.lba.get(root), v.sizes.get(root), true);
    for (const [at, n] of [[190, 128], [318, 128], [446, 128], [574, 128], [702, 37], [739, 37], [776, 37]]) text(at, n, '');
    const two = n => String(n).padStart(2, '0'), when = ascii(date.getFullYear() + [date.getMonth() + 1, date.getDate(), date.getHours(), date.getMinutes(), date.getSeconds()].map(two).join('') + '00');
    for (const at of [813, 830]) head.set(when, o + at), head[o + at + 16] = stamp[6];
    for (const at of [847, 864]) head.set(ascii('0'.repeat(16)), o + at);
    head[o + 881] = 1;

    let a = v.little * SECTOR, b = v.big * SECTOR;
    for (const d of v.dirs) {
      const n = d[v.key].length, parent = v.dirs.indexOf(d.parent) + 1;
      for (const [p, order] of [[a, true], [b, false]]) head[p] = n, view.setUint32(p + 2, v.lba.get(d), order), view.setUint16(p + 6, parent, order), head.set(d[v.key], p + 8);
      a += 8 + n + n % 2, b += 8 + n + n % 2;
      let at = v.lba.get(d) * SECTOR;
      at = record(at, [0], v.lba.get(d), v.sizes.get(d), true);
      at = record(at, [1], v.lba.get(d.parent), v.sizes.get(d.parent), true);
      for (const k of v.sorted(d)) {
        if (at % SECTOR + v.length(k[v.key].length) > SECTOR) at = sectors(at) * SECTOR;
        at = record(at, k[v.key], k.kids ? v.lba.get(k) : k.lba, k.kids ? v.sizes.get(k) : k.size, !!k.kids);
      }
    }
  });
  head.set([255, ...ascii('CD001'), 1], 18 * SECTOR);
  return { head, files: list.filter(f => f.size).map(({ lba, blob }) => ({ lba, blob })), used, total };
}

// ---- sectors: 2352 bytes, with the checksums that drives use to repair what they can't read
export const RAW = 2352;
const EDC = new Uint32Array(256), TWICE = new Uint8Array(256), THIRD = new Uint8Array(256);
for (let i = 0; i < 256; i++) {
  let v = i;
  for (let k = 0; k < 8; k++) v = v >>> 1 ^ (v & 1 ? 0xd8018001 : 0);
  EDC[i] = v;
  TWICE[i] = i << 1 ^ (i & 128 ? 0x11d : 0);
  THIRD[i ^ TWICE[i]] = i;
}
function parity(s, o, majors, minors, majorStep, minorStep, at) {
  const size = majors * minors;
  for (let major = 0; major < majors; major++) {
    let i = (major >> 1) * majorStep + (major & 1), a = 0, b = 0;
    for (let minor = 0; minor < minors; minor++) {
      const v = s[o + 12 + i];
      if ((i += minorStep) >= size) i -= size;
      a = TWICE[a ^ v], b ^= v;
    }
    a = THIRD[TWICE[a] ^ b];
    s[o + at + major] = a, s[o + at + major + majors] = a ^ b;
  }
}
const bcd = n => Math.floor(n / 10) << 4 | n % 10;
// Completes the sector at s[o]: its 2048 bytes of data are in place from s[o + 16], the rest is 0. Mode 1, as computers burn it.
export function finish(s, o, lba) {
  const t = lba + 150;
  s.fill(255, o + 1, o + 11);
  s[o + 12] = bcd(Math.floor(t / 4500)), s[o + 13] = bcd(Math.floor(t / 75) % 60), s[o + 14] = bcd(t % 75), s[o + 15] = 1;
  let edc = 0;
  for (let i = o; i < o + 2064; i++) edc = edc >>> 8 ^ EDC[(edc ^ s[i]) & 255];
  s[o + 2064] = edc, s[o + 2065] = edc >>> 8, s[o + 2066] = edc >>> 16, s[o + 2067] = edc >>> 24;
  parity(s, o, 86, 24, 2, 86, 2076);
  parity(s, o, 52, 43, 86, 88, 2248);
}
export const cue = name => `FILE "${name}.bin" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n`;

// Calls write(piece) with the .bin file from beginning to end, and progress(0 to 1). A piece is only valid until write is done.
export async function writeBin({ head, files, total }, write, progress = () => {}) {
  const MANY = 512, out = new Uint8Array(MANY * RAW), data = new Uint8Array(MANY * SECTOR);
  let lba = 0, filled = 0;                  // sectors in `data` start at lba; bytes in it
  const flush = async () => {
    const n = sectors(filled);
    data.fill(0, filled, n * SECTOR);
    out.fill(0);
    for (let i = 0; i < n; i++) out.set(data.subarray(i * SECTOR, (i + 1) * SECTOR), i * RAW + 16), finish(out, i * RAW, lba + i);
    await write(out.subarray(0, n * RAW));
    lba += n, filled = 0;
    progress(lba / total);
  };
  const put = async p => {
    for (let at = 0; at < p.length;) {
      const n = Math.min(p.length - at, data.length - filled);
      data.set(p.subarray(at, at + n), filled);
      at += n, filled += n;
      if (filled === data.length) await flush();
    }
  };
  const align = () => { const to = sectors(filled) * SECTOR; data.fill(0, filled, to); filled = to; };
  await put(head);
  for (const f of files) {
    if (lba + filled / SECTOR !== f.lba) throw new Error('The disc is not laid out right.');
    for (let at = 0; at < f.blob.size; at += 4 << 20) await put(new Uint8Array(await f.blob.slice(at, at + (4 << 20)).arrayBuffer()));
    align();
    if (filled === data.length) await flush();
  }
  const empty = new Uint8Array(data.length);
  while (lba + filled / SECTOR < total) await put(empty.subarray(0, Math.min(empty.length, (total - lba) * SECTOR - filled)));
  if (filled) await flush();
}
