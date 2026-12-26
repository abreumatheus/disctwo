// Pictures as the PlayStation wants them: at most 144 x 144 pixels of 15 bits. See src/art/art.h.
export const SIDE = 144;

// null: not a TIM. Otherwise its size, and whether disctwo can show it.
export function timSize(p) {
  if (p.length < 20 || p[0] !== 16 || p[1] || p[2] || p[3] || p[4] > 15 || p[5] || p[6] || p[7]) return null;
  const w = p[16] | p[17] << 8, h = p[18] | p[19] << 8;
  return { w, h, usable: p[4] === 2 && w > 1 && h > 0 && w <= SIDE && h <= SIDE && p.length >= 20 + w * h * 2 };
}

// The largest size that fits, in the shape of the original. Never larger than that; the width is even.
export function fit(w, h) {
  const k = Math.min(1, SIDE / w, SIDE / h);
  return [Math.max(2, Math.round(w * k) & ~1), Math.max(1, Math.round(h * k))];
}

// `rgba`: w x h pixels without transparency, 4 bytes each. Every new pixel is the average of the area it covers.
export function shrink(rgba, w, h, W, H) {
  const across = new Float32Array(W * h * 3), out = new Float32Array(W * H * 3);
  const pass = (from, step, line, n, N, lines, to, toStep, toLine, channels) => {
    for (let i = 0; i < N; i++) {
      const a = i * n / N, b = (i + 1) * n / N;
      for (let j = Math.floor(a); j < b; j++) {
        const part = (Math.min(b, j + 1) - Math.max(a, j)) / (b - a);
        if (part > 0) for (let l = 0; l < lines; l++) for (let c = 0; c < 3; c++) to[(l * toLine + i * toStep) * 3 + c] += from[(l * line + j * step) * channels + c] * part;
      }
    }
  };
  pass(rgba, 1, w, w, W, h, across, 1, W, 4);
  pass(across, W, 1, h, H, W, out, W, 1, 3);
  return out;
}

// Rounding to 32 shades per colour leaves an error. Passing it on to the pixels around (Floyd-Steinberg) hides the steps.
export function makeTim(rgb, w, h) {
  const p = Float32Array.from(rgb), out = new Uint8Array(20 + w * h * 2), view = new DataView(out.buffer);
  [16, 2, 12 + w * h * 2, 0, w | h << 16].forEach((v, i) => view.setUint32(i * 4, v, true));
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      let pixel = 0;
      for (let c = 0; c < 3; c++) {
        const i = (y * w + x) * 3 + c, v = Math.max(0, Math.min(31, Math.round(p[i] * 31 / 255))), e = (p[i] - v * 255 / 31) / 16;
        pixel |= v << 5 * c;
        if (x + 1 < w) p[i + 3] += e * 7;
        if (y + 1 < h) {
          if (x) p[i + (w - 1) * 3] += e * 3;
          p[i + w * 3] += e * 5;
          if (x + 1 < w) p[i + (w + 1) * 3] += e;
        }
      }
      view.setUint16(20 + (y * w + x) * 2, pixel, true);
    }
  return out;
}

// For the picture of the TV
export function timPixels(p) {
  const { w, h } = timSize(p), out = new Uint8ClampedArray(w * h * 4);
  for (let i = 0; i < w * h; i++) {
    const v = p[20 + 2 * i] | p[21 + 2 * i] << 8;
    for (let c = 0; c < 3; c++) { const s = v >> 5 * c & 31; out[4 * i + c] = s << 3 | s >> 2; }
    out[4 * i + 3] = 255;
  }
  return { w, h, data: out };
}
