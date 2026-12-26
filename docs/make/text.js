// Text the way the player shows it: src/player/text.hh. Characters its font doesn't have become '?'.
export function onTv(s) {
  let out = '';
  for (const ch of s.normalize('NFC')) {
    let c = ch.codePointAt(0);
    if (c >= 0x300 && c < 0x370) continue;
    if (c >= 0x2018 && c <= 0x201b) c = 39;
    else if (c >= 0x201c && c <= 0x201f) c = 34;
    else if (c >= 0x2010 && c <= 0x2015) c = 45;
    else if (c === 0x2026) c = 46;
    else if (c < 32 || (c > 126 && c < 160) || c > 255) c = 63;
    out += String.fromCharCode(c);
  }
  return out;
}

// At most n characters, without cutting one in half
export function cut(s, n) {
  if (s.length <= n) return s;
  const c = s.charCodeAt(n - 1);
  return s.slice(0, c >= 0xd800 && c < 0xdc00 ? n - 1 : n);
}

export const clock = s => `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, '0')}`;
