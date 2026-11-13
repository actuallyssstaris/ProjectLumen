/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// The avatar maker's GIF encoder (Zhi's avatarPalette, avatarIndexer, avatarLzw, avatarGif): one 255-colour palette by
// popularity of 5-bit boxes, LZW, frames after the first keep only the changed box (the rest transparent, disposal "leave").
// Input = RGBA pixel arrays (ImageData.data), so it runs without a DOM (the Node tests use it as it is).

function palette(images) {
  const counts = new Uint32Array(32768), sums = new Float64Array(32768 * 3);
  for (const d of images) for (let p = 0; p < d.length; p += 12) {
    const k = ((d[p] >> 3) << 10) | ((d[p + 1] >> 3) << 5) | (d[p + 2] >> 3);
    counts[k]++; sums[k * 3] += d[p]; sums[k * 3 + 1] += d[p + 1]; sums[k * 3 + 2] += d[p + 2];
  }
  const boxes = [];
  for (let k = 0; k < 32768; k++) if (counts[k]) boxes.push(k);
  boxes.sort((a, b) => counts[b] - counts[a]);
  const pal = boxes.slice(0, 255).map((k) => [0, 1, 2].map((c) => Math.round(sums[k * 3 + c] / counts[k])));
  while (pal.length < 256) pal.push([0, 0, 0]);
  return pal;
}

function indexer(pal) {
  const cache = new Int16Array(32768).fill(-1);
  return (r, g, b) => {
    const k = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
    if (cache[k] >= 0) return cache[k];
    let best = 0, bd = 1e9;
    for (let i = 0; i < 255; i++) {
      const dr = pal[i][0] - r, dg = pal[i][1] - g, db = pal[i][2] - b, d = dr * dr * 2 + dg * dg * 4 + db * db * 3;
      if (d < bd) { bd = d; best = i; }
    }
    cache[k] = best;
    return best;
  };
}

function lzw(indexes, bytes) {
  const out = [];
  let acc = 0, nbits = 0, codeSize = 9, next = 258;
  const dict = new Map();
  const emit = (code) => { acc |= code << nbits; nbits += codeSize; while (nbits >= 8) { out.push(acc & 255); acc >>>= 8; nbits -= 8; } };
  emit(256);
  let prefix = -1;
  for (let p = 0; p < indexes.length; p++) {
    const k = indexes[p];
    if (prefix < 0) { prefix = k; continue; }
    const key = prefix * 256 + k, hit = dict.get(key);
    if (hit !== undefined) { prefix = hit; continue; }
    emit(prefix);
    if (next < 4096) {
      dict.set(key, next++);
      if (next > (1 << codeSize) && codeSize < 12) codeSize++;
    } else { emit(256); dict.clear(); next = 258; codeSize = 9; }
    prefix = k;
  }
  emit(prefix); emit(257);
  if (nbits > 0) out.push(acc & 255);
  bytes.push(8);
  for (let o = 0; o < out.length; o += 255) {
    const len = Math.min(255, out.length - o);
    bytes.push(len);
    for (let q = 0; q < len; q++) bytes.push(out[o + q]);
  }
  bytes.push(0);
}

// GIF89a, looping: frames = [{data: RGBA of size*size, delay: ms}].
export function encodeGif(frames, size) {
  const bytes = [];
  const push = (...a) => { for (const x of a) bytes.push(x); };
  const word = (v) => push(v & 255, (v >> 8) & 255);
  const pal = palette(frames.map((f) => f.data)), index = indexer(pal);
  for (const ch of 'GIF89a') push(ch.charCodeAt(0));
  word(size); word(size); push(0xf7, 255, 0);
  for (const c of pal) push(c[0], c[1], c[2]);
  push(0x21, 0xff, 11); for (const ch of 'NETSCAPE2.0') push(ch.charCodeAt(0)); push(3, 1, 0, 0, 0);
  const n = size * size;
  let shown = null;
  for (const fr of frames) {
    const d = fr.data, idx = new Uint8Array(n);
    for (let p = 0, q = 0; q < n; p += 4, q++) idx[q] = index(d[p], d[p + 1], d[p + 2]);
    let x0 = 0, y0 = 0, x1 = size - 1, y1 = size - 1;
    if (shown) {
      x0 = size; y0 = size; x1 = -1; y1 = -1;
      for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) if (idx[y * size + x] !== shown[y * size + x]) {
        if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
      }
      if (x1 < 0) { x0 = y0 = x1 = y1 = 0; }
    }
    const w = x1 - x0 + 1, h = y1 - y0 + 1, part = new Uint8Array(w * h);
    for (let yy = 0; yy < h; yy++) for (let xx = 0; xx < w; xx++) {
      const at = (y0 + yy) * size + x0 + xx;
      part[yy * w + xx] = shown && idx[at] === shown[at] ? 255 : idx[at];
    }
    push(0x21, 0xf9, 4, shown ? 0x05 : 0x04); word(Math.max(2, Math.round(fr.delay / 10))); push(255, 0);
    push(0x2c); word(x0); word(y0); word(w); word(h); push(0);
    lzw(part, bytes);
    if (!shown) shown = idx; else shown.set(idx);
  }
  push(0x3b);
  return new Uint8Array(bytes);
}
