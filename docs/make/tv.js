// Draws the player's now playing screen: the same places, colours and font as App::drawBig in src/player/main.cpp.
import { GLYPHS } from './glyphs.js';
import { clock, onTv } from './text.js';
import { SIDE, timPixels } from './tim.js';

const BACK = '#0a0c18', TEXT = '#d0d4e0', DIM = '#788098', ACCENT = '#ffb848', BAR = '#283868', PINK = '#f088d0', LEFT = 16, COLS = 36;

export function drawTv(canvas, song) {
  const g = canvas.getContext('2d');
  const box = (x, y, w, h, c) => { g.fillStyle = c; g.fillRect(x, y, w, h); };
  const text = (x, y, s, c, w = 8, h = 8) => {
    g.fillStyle = c;
    [...s].slice(0, COLS).forEach((ch, i) => {
      const at = ((s.length > COLS && i >= COLS - 2 ? 46 : ch.charCodeAt(0)) - 32) * 8;
      for (let r = 0; r < 8; r++) for (let b = 0; b < 8; b++) if (GLYPHS[at + r] >> b & 1) g.fillRect(x + i * w + b * w / 8, y + r * h / 8, w / 8, h / 8);
    });
  };
  const middle = (y, s, c, w = 8, h = 8) => text(160 - Math.min(s.length, COLS) * w / 2, y, s, c, w, h), right = (y, s, c) => text(LEFT + (COLS - s.length) * 8, y, s, c);

  box(0, 0, 320, 240, BACK);
  if (!song) {
    text(LEFT, 18, 'disctwo', ACCENT), text(LEFT, 88, 'Please insert disc 2', TEXT);
    ['Drop your songs on this page to make', 'one. This is how they will look on', 'the TV.'].forEach((s, i) => text(LEFT, 104 + 12 * i, s, DIM));
    return;
  }
  const title = onTv(song.title), by = onTv([song.artist, song.album].filter(Boolean).join(' - '));
  if (song.tim) {
    const { w, h, data } = timPixels(song.tim);
    g.putImageData(new ImageData(data, w, h), 160 - (w >> 1), 11 + (SIDE - h >> 1));
  }
  const y = song.tim ? 168 : 88;
  if (title.length <= 18) middle(y, title, TEXT, 16, 16); else middle(y, title, TEXT, 8, 16);
  middle(y + 18, by, DIM);
  if (song.seconds) box(LEFT, 198, COLS * 8, 3, BAR);
  text(LEFT, 206, `0:00 / ${clock(song.seconds)}`, TEXT), right(206, song.format, DIM);
  for (const [dx, dy, w, h] of [[0, 0, 8, 1], [0, 6, 8, 1], [0, 0, 2, 7], [6, 0, 2, 7]]) box(LEFT + 31 * 8 - 4 + dx, 217 + dy, w, h, PINK);
  right(217, 'Help', DIM);
}
