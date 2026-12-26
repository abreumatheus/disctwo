// The page: the list of songs, their tags and covers, and saving the disc.
import { TAG, Refused, isMusic, readSong, writeSong } from './songs.js';
import { fit, makeTim, shrink, timSize } from './tim.js';
import { LIMIT, MAX_SONGS, cue, fileName, folderName, layOut, listName, placeSongs, playlist } from './disc.js';
import { clock, onTv } from './text.js';
import { drawTv } from './tv.js';

const $ = id => document.getElementById(id), body = document.body;
const FIELDS = ['title', 'artist', 'album', 'folder'];
// { id, file, folder, cover: a TIM or null, blob: the copy with new tags, made when needed }, and what readSong returns
let songs = [];
let chosen = new Set(), last = null, from = null;       // ids; the last one clicked, and where a range starts
let problems = [], ids = 0, unsaved = false, saving = false, reading = false;

const picked = () => songs.filter(s => chosen.has(s.id));
const el = (tag, text, className) => { const e = document.createElement(tag); if (text !== undefined) e.textContent = text; if (className) e.className = className; return e; };

// ---- covers
const covers = new Map();           // the same picture gives the same TIM, which disctwo then loads only once
async function toTim(bytes) {
  const key = [...new Uint8Array(await crypto.subtle.digest('SHA-256', bytes))].join();
  if (!covers.has(key)) covers.set(key, await convert(bytes));
  return covers.get(key);
}
async function convert(bytes) {
  const tim = timSize(bytes);
  if (tim) {
    if (!tim.usable) throw new Error('not a 16-bit TIM of up to 144x144');
    return bytes.slice(0, 20 + tim.w * tim.h * 2);
  }
  const picture = await createImageBitmap(new Blob([bytes])), k = Math.min(1, 4096 / Math.max(picture.width, picture.height));
  const canvas = el('canvas'), w = canvas.width = Math.max(1, Math.round(picture.width * k)), h = canvas.height = Math.max(1, Math.round(picture.height * k)), g = canvas.getContext('2d', { willReadFrequently: true });
  g.fillStyle = '#0a0c18', g.fillRect(0, 0, w, h);      // behind transparent ones
  g.drawImage(picture, 0, 0, w, h);
  picture.close();
  const [W, H] = fit(w, h);
  return makeTim(shrink(g.getImageData(0, 0, w, h).data, w, h, W, H), W, H);
}

// ---- adding songs: a list of { file, folder, asked }. `asked`: chosen by itself, so say it if it isn't music.
let adding = Promise.resolve();
const byName = new Intl.Collator('en', { numeric: true, sensitivity: 'base' });
function add(files) {
  return adding = adding.then(() => addNow(files)).catch(e => problem('Adding songs', e.message)).finally(() => { reading = false, changed(); });
}
async function addNow(files) {
  files = files.filter(f => f.asked || isMusic(f.file.name)).sort((a, b) => byName.compare(`${a.folder}/${a.file.name}`, `${b.folder}/${b.file.name}`));
  const added = [];
  let drawn = 0;
  reading = true, body.classList.remove('full'), $('bar').setAttribute('aria-label', 'Reading songs');
  for (const [i, { file, folder }] of files.entries()) {
    if (Date.now() - drawn > 100) setBar(i / files.length * 100), $('status').textContent = `Reading ${i + 1} of ${files.length}...`, await new Promise(r => setTimeout(r)), drawn = Date.now();
    const name = folder ? `${folder}/${file.name}` : file.name;
    if (songs.length + added.length >= MAX_SONGS) { problem(name, `disctwo plays up to ${MAX_SONGS} songs per disc.`); continue; }
    try {
      const s = { ...await readSong(file), id: ++ids, file, folder: folderName(folder), cover: null, blob: null };
      if (s.picture) try { s.cover = await toTim(s.picture); } catch { problem(name, "Added without its cover, which can't be read.", true); }
      s.picture = null;
      added.push(s);
    } catch (e) {
      problem(name, e instanceof Refused ? e.message : "This file can't be read.");
    }
  }
  songs.push(...added);
  if (added.length) unsaved = true, chosen = new Set([added[0].id]), last = from = added[0].id;
}
function problem(name, why, added = false) { problems.push({ name, why, added }); showProblems(); }
function showProblems() {
  $('problems').hidden = !problems.length;
  $('problemsTitle').textContent = `${problems.some(p => p.added) ? 'Problems' : 'Not added'}: ${problems.length}`;
  $('problemList').replaceChildren(...problems.map(p => { const li = el('li', p.name); li.append(el('span', p.why)); return li; }));
}
async function dropped(items) {
  const files = [], entries = [...items].map(i => i.webkitGetAsEntry?.() || i.getAsFile()).filter(Boolean);     // all at once: they are gone after the first await
  const walk = async (e, folder, asked) => {
    if (e instanceof File) return files.push({ file: e, folder, asked });
    if (e.isFile) return files.push({ file: await new Promise((yes, no) => e.file(yes, no)), folder, asked });
    const reader = e.createReader(), inside = folder ? `${folder}/${e.name}` : e.name;
    for (let some; (some = await new Promise((yes, no) => reader.readEntries(yes, no))).length;) for (const k of some) await walk(k, inside, false);
  };
  for (const e of entries) try { await walk(e, '', true); } catch { problem(e.name, "This can't be read."); }
  return add(files);
}

// ---- drawing
function changed() { showList(); showChosen(); showSize(); }

function showList() {
  const folders = new Set(songs.map(s => s.folder)), rows = [];
  songs.forEach((s, i) => {
    if (folders.size > 1 || s.folder) if (!i || songs[i - 1].folder !== s.folder) { const f = el('li', `/${s.folder}`, 'folder'); f.setAttribute('role', 'presentation'); rows.push(f); }
    const li = el('li');
    li.id = `song${s.id}`, li.draggable = true, li.setAttribute('role', 'option');
    li.append(el('span', String(i + 1).padStart(Math.max(2, String(songs.length).length), '0')), el('span', s.title || '(no title)', 'grow'), el('span', clock(s.seconds)));
    rows.push(li);
  });
  $('list').replaceChildren(...rows);
  $('empty').hidden = songs.length > 0;
  $('hint').hidden = songs.length < 2;
  const names = new Set([...folders].filter(Boolean));
  $('folders').replaceChildren(...[...names].map(f => { const o = el('option'); o.value = f; return o; }));
  paint();
}
function paint() {
  for (const li of $('list').children) if (li.id) li.setAttribute('aria-selected', chosen.has(+li.id.slice(4)));
  if (last && chosen.size) $('list').setAttribute('aria-activedescendant', `song${last}`); else $('list').removeAttribute('aria-activedescendant');
  $('remove').disabled = !chosen.size;
}

function showChosen() {
  const some = picked(), one = some.length === 1 ? some[0] : null, tagged = some.filter(s => s.kind !== 'wav');
  $('fields').disabled = !some.length;
  $('which').textContent = !some.length ? 'No song selected' : one ? `Song ${songs.indexOf(one) + 1}` : `${some.length} songs selected`;
  for (const f of FIELDS) {
    const input = $(f), of = f === 'folder' || f === 'title' ? some : tagged, values = new Set(of.map(s => s[f]));
    input.disabled = !of.length || (f === 'title' && !one);
    if (document.activeElement !== input) input.value = values.size === 1 && !input.disabled ? [...values][0] : '';
    input.placeholder = values.size > 1 ? (f === 'title' ? '' : 'Several') : f === 'folder' ? 'None' : '';
  }
  $('cover').disabled = !tagged.length, $('noCover').disabled = !tagged.some(s => s.cover);
  showTv();
}
function showTv() {
  const s = songs.find(s => s.id === last && chosen.has(s.id)) || picked()[0];
  // Without a title in its tags, disctwo shows a song's name in the playlist.
  const name = s && listName(songs.indexOf(s), songs.length, s.title), wav = s?.kind === 'wav';
  const shown = s && { title: wav || !s.title ? name : s.title, artist: wav ? '' : s.artist, album: wav ? '' : s.album, tim: s.cover, seconds: s.seconds, format: s.format };
  drawTv($('tv'), shown);
  $('tv').setAttribute('aria-label', s ? `How it looks on the TV: ${[shown.title, shown.artist, shown.album].filter(Boolean).map(onTv).join(', ')}, ${s.cover ? 'with' : 'without'} a cover` : 'The TV, without a disc');
  const all = s ? [shown.title, shown.artist, shown.album].join('') : '';
  $('note').textContent = wav ? "disctwo reads no tags in WAV files. It shows the song's number and title from the playlist."
    : all && onTv(all).split('?').length > all.split('?').length ? "disctwo's font has Western European letters only. Others show as a question mark." : '';
}

// ---- the disc
function makeDisc() {
  const places = placeSongs(songs), list = new Blob([playlist(songs, places)]);
  for (const s of songs) s.blob ||= writeSong(s.file, s, s.cover);
  return layOut([{ dirs: [], name: 'playlist.m3u', blob: list }, ...songs.map((s, i) => ({ ...places[i], blob: s.blob }))], $('disc').value.trim() || 'MUSIC');
}
const mb = sectors => Math.ceil(sectors / 512);
function showSize() {
  if (saving || reading) return;
  $('bar').setAttribute('aria-label', 'Space used on the disc');
  const used = songs.length ? makeDisc().used + 150 : 0, over = used - LIMIT;
  body.classList.toggle('full', over > 0);
  setBar(Math.min(100, used / LIMIT * 100));
  $('status').textContent = !songs.length ? 'Empty. A disc holds 700 MB.' : `${songs.length} song${songs.length > 1 ? 's' : ''}, ${mb(used)} of 700 MB` + (over > 0 ? `. Remove ${mb(over)} MB to save it.` : '');
  $('save').disabled = !songs.length || over > 0;
}
function setBar(percent) { $('bar').firstChild.style.width = `${percent}%`; $('bar').setAttribute('aria-valuenow', Math.round(percent)); }
let sizeLater;
const showSizeSoon = () => { clearTimeout(sizeLater); sizeLater = setTimeout(showSize, 200); };

const WHY = {
  QuotaExceededError: 'There is not enough free space.', NotReadableError: 'A song could not be read. Was it moved or changed? Remove it and add it again.', NotFoundError: 'A song or the folder is gone. Was it moved?',
  NotAllowedError: 'The browser was not allowed to write there.', NoModificationAllowedError: 'The file is in use by another program or tab.',
};
let worker;
const write = job => new Promise((yes, no) => {
  worker = new Worker('worker.js', { type: 'module' });
  worker.onmessage = ({ data }) => {
    if (data.progress !== undefined) return setBar(data.progress * 100), $('status').textContent = `Saving... ${Math.floor(data.progress * 100)}%`;
    if (data.finishing) return setBar(100), $('cancel').disabled = true, $('status').textContent = 'Finishing...';      // the browser still has to put it on the disk
    worker.terminate();
    if (data.done) yes(); else no(Object.assign(new Error(data.message), { name: data.error }));
  };
  worker.onerror = e => no(new Error(e.message || 'The page could not load completely. Reload it and try again.'));
  worker.postMessage(job);
});
const cleanStore = async () => { const store = await navigator.storage.getDirectory(); for await (const name of store.keys()) await store.removeEntry(name).catch(() => {}); return store; };

async function save() {
  const name = fileName($('disc').value), files = [`${name}.bin`, `${name}.cue`];
  let folder;
  if (window.showDirectoryPicker) {
    try { folder = await showDirectoryPicker({ id: 'disctwo', mode: 'readwrite' }); } catch (e) { if (e.name === 'AbortError') return; throw e; }
    const there = [];
    for (const f of files) if (await folder.getFileHandle(f).then(() => true, () => false)) there.push(f);
    if (there.length && !confirm(`${there.join(' and ')} ${there.length > 1 ? 'are' : 'is'} in that folder already. Replace?`)) return;
    folder.had = there;
  }
  await adding;
  const disc = makeDisc();
  saving = true, body.classList.remove('full'), $('main').inert = $('disc').disabled = true, $('save').hidden = true, $('cancel').hidden = false, $('cancel').disabled = false, setBar(0), $('status').textContent = 'Saving...';
  $('bar').setAttribute('aria-label', 'Saving the disc');
  try {
    if (folder) {
      try {
        await write({ disc, handle: await folder.getFileHandle(files[0], { create: true }) });
        const out = await (await folder.getFileHandle(files[1], { create: true })).createWritable();
        await out.write(cue(name)), await out.close();
      } catch (e) {
        for (const f of files) if (!folder.had.includes(f)) await folder.removeEntry(f).catch(() => {});      // empty, or half of a pair
        throw e;
      }
      $('saved').textContent = `${files[0]} and ${files[1]} are in the folder "${folder.name}". Keep them together.`;
    } else {
      let store;
      try { store = await cleanStore(); } catch { throw new Error('This browser gives the page no room to work. Private windows often don\'t: use a normal one, or Chrome or Edge.'); }
      const { quota, usage } = await navigator.storage.estimate();
      if (quota - usage < disc.total * 2352) throw Object.assign(new Error(), { name: 'QuotaExceededError' });
      await write({ disc, name: files[0] });
      const link = (a, file, blob) => { URL.revokeObjectURL(a.href); a.href = URL.createObjectURL(blob), a.download = a.textContent = file; };
      link($('bin'), files[0], await (await store.getFileHandle(files[0])).getFile()), link($('cue'), files[1], new Blob([cue(name)]));
      $('saved').textContent = `Download both files into the same folder. If the browser changes a name, such as "${name} (1).bin", change it back: the .cue file looks for ${files[0]}.`;
    }
    $('downloads').hidden = !!folder;
    $('command').textContent = `cdrdao write ${name.includes(' ') ? `"${files[1]}"` : files[1]}`;
    unsaved = false;
    $('done').showModal();
  } finally {
    saving = false, $('main').inert = $('disc').disabled = false, $('save').hidden = false, $('cancel').hidden = true;
    showSize();
  }
}
$('save').onclick = () => save().catch(e => { if (e.name !== 'AbortError') $('status').textContent = `Not saved. ${WHY[e.name] || e.message}`; });
$('cancel').onclick = () => { $('cancel').disabled = true; worker?.postMessage({ cancel: true }); };

// ---- selecting, moving and removing
function choose(id, { range, toggle } = {}) {
  if (range && from) {
    const [a, b] = [from, id].map(x => songs.findIndex(s => s.id === x)).sort((a, b) => a - b);
    chosen = new Set(songs.slice(a, b + 1).map(s => s.id));
  } else if (toggle) { chosen.has(id) ? chosen.delete(id) : chosen.add(id); from = id; } else chosen = new Set([id]), from = id;
  last = id;
  paint(), showChosen();
}
const show = id => $(`song${id}`)?.scrollIntoView({ block: 'nearest' });
function moveTo(index) {                            // the chosen songs, to in front of the one that is at `index` now
  const moving = picked(), before = songs.slice(0, index).filter(s => !chosen.has(s.id)), after = songs.slice(index).filter(s => !chosen.has(s.id));
  songs = [...before, ...moving, ...after], unsaved = true;
  changed(), show(last);
}
function removeChosen() {
  const at = songs.findIndex(s => chosen.has(s.id));
  if (at < 0) return;
  songs = songs.filter(s => !chosen.has(s.id)), unsaved = true;
  const next = songs[Math.min(at, songs.length - 1)];
  chosen = new Set(next ? [next.id] : []), last = from = next?.id ?? null;
  changed(), $('list').focus();
}
const rowOf = e => e.target.closest?.('#list li[id]');
$('list').onclick = e => { const li = rowOf(e); if (li) choose(+li.id.slice(4), { range: e.shiftKey, toggle: e.ctrlKey || e.metaKey }); };
$('list').onkeydown = e => {
  const at = songs.findIndex(s => s.id === last), to = { ArrowUp: at - 1, ArrowDown: at + 1, Home: 0, End: songs.length - 1 }[e.key];
  if (!songs.length) return;
  if (e.altKey && (e.key === 'ArrowUp' || e.key === 'ArrowDown')) {
    const places = songs.flatMap((s, i) => chosen.has(s.id) ? [i] : []);
    if (places.length) moveTo(e.key === 'ArrowUp' ? Math.max(0, places[0] - 1) : Math.min(songs.length, places.at(-1) + 2));
  } else if (to !== undefined) { const id = songs[Math.max(0, Math.min(songs.length - 1, to))].id; choose(id, { range: e.shiftKey }), show(id); }
  else if (e.key === ' ' && last) choose(last, { toggle: true });
  else if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'a') chosen = new Set(songs.map(s => s.id)), paint(), showChosen();
  else if (e.key === 'Delete' || e.key === 'Backspace') removeChosen();
  else return;
  e.preventDefault();
};
$('remove').onclick = removeChosen;

// Dragging songs within the list, and files from outside
let dragged = false, target = null;
const mark = () => { for (const li of $('list').querySelectorAll('.before, .after')) li.classList.remove('before', 'after'); };
$('list').ondragstart = e => {
  const li = rowOf(e);
  if (!li) return;
  if (!chosen.has(+li.id.slice(4))) choose(+li.id.slice(4));
  dragged = true, e.dataTransfer.effectAllowed = 'move', e.dataTransfer.setData('text/plain', '');
};
$('list').ondragend = () => { dragged = false, target = null, mark(); };
$('list').ondragover = e => {
  if (!dragged) return;
  mark();
  const rows = [...$('list').querySelectorAll('li[id]')], i = rows.findIndex(li => { const r = li.getBoundingClientRect(); return e.clientY < r.top + r.height / 2; });
  target = i < 0 ? rows.length : i;
  if (i < 0) rows.at(-1).classList.add('after'); else rows[i].classList.add('before');
  const box = $('list').getBoundingClientRect();
  if (e.clientY < box.top + 24) $('list').scrollTop -= 8; else if (e.clientY > box.bottom - 24) $('list').scrollTop += 8;
};
const hasFiles = e => !dragged && e.dataTransfer.types.includes('Files');
document.ondragover = e => { e.preventDefault(); if (hasFiles(e) && !saving) body.classList.add('dropping'); else if (!dragged) e.dataTransfer.dropEffect = 'none'; };
document.ondragleave = e => { if (!e.relatedTarget) body.classList.remove('dropping'); };
document.ondrop = e => {
  e.preventDefault(), body.classList.remove('dropping');
  if (dragged) { if (target !== null) moveTo(target); } else if (hasFiles(e) && !saving) dropped(e.dataTransfer.items);
};

// ---- buttons and fields
const picker = (button, input, then) => { $(button).onclick = () => $(input).click(); $(input).onchange = () => { const files = [...$(input).files]; $(input).value = ''; if (files.length) then(files); }; };
picker('add', 'pick', files => add(files.map(file => ({ file, folder: '', asked: true }))));
picker('addFolder', 'pickFolder', files => add(files.map(file => ({ file, folder: file.webkitRelativePath.split('/').slice(0, -1).join('/'), asked: false }))));
picker('cover', 'pickCover', async ([file]) => {
  const to = picked().filter(s => s.kind !== 'wav');
  try {
    const tim = await toTim(new Uint8Array(await file.arrayBuffer()));
    for (const s of to) s.cover = tim, s.blob = null;
    unsaved = true, showChosen(), showSize();
  } catch (e) { $('note').textContent = `This picture can't be used${/TIM/.test(e.message) ? `: ${e.message}` : ''}. Try a JPEG or PNG.`; }
});
$('noCover').onclick = () => { for (const s of picked()) s.cover = s.blob = null; unsaved = true, showChosen(), showSize(); };
$('dismiss').onclick = () => { problems = [], showProblems(); };
for (const f of FIELDS) {
  $(f).oninput = () => {
    const value = $(f).value;
    for (const s of picked()) if (f === 'title' || f === 'folder' || s.kind !== 'wav') s[f] = f === 'folder' ? folderName(value) : value.slice(0, TAG).trim(), s.blob = null;
    unsaved = true, showList(), showTv(), showSizeSoon();
  };
  $(f).onchange = () => { const some = picked(); if (some.length && new Set(some.map(s => s[f])).size === 1) $(f).value = some[0][f]; };
}
$('disc').oninput = showSizeSoon;
addEventListener('beforeunload', e => { if (saving || (unsaved && songs.length)) e.preventDefault(); });

if (!window.showDirectoryPicker) navigator.storage?.getDirectory?.().then(cleanStore).catch(() => {});      // what an earlier visit left behind
document.fonts.load('16px disctwo').finally(changed);
