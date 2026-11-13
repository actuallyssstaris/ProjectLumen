// Themes editor (★ AniketosHEN, not from ZhiThemes): reads the DDS textures Home draws behind the row (its stock
// bg_hub_default.dds, a system tile's bg_NPXS*.dds) so the Console look can show them like the TV. Only the first level;
// uncompressed 32-bit, BC1, BC2, BC3 and BC7 (13.42 draws its 4K art as BC7). Always opaque: these are full-screen
// backgrounds. A block texture wider than 2048 comes out at a quarter size (one pixel per 4x4 block, its average), plenty for
// the preview and 16 times less memory. Pure (no DOM): Node tests load it.

const DXGI = { 28: 'rgba', 29: 'rgba', 87: 'bgra', 91: 'bgra', 88: 'bgra', 93: 'bgra', 71: 'bc1', 72: 'bc1', 74: 'bc2', 75: 'bc2', 77: 'bc3', 78: 'bc3', 98: 'bc7', 99: 'bc7' };
const FOURCC = { DXT1: 'bc1', DXT2: 'bc2', DXT3: 'bc2', DXT4: 'bc3', DXT5: 'bc3' };
const MAX_SIDE = 8192;

// The texture's format and where its pixels start, or null when it is not a DDS this page can read.
export function ddsInfo(buf) {
  if (!buf || buf.byteLength < 128) return null;
  const v = new DataView(buf);
  if (v.getUint32(0, true) !== 0x20534444 || v.getUint32(4, true) !== 124) return null; // "DDS ", header size
  const height = v.getUint32(12, true), width = v.getUint32(16, true);
  if (!width || !height || width > MAX_SIDE || height > MAX_SIDE) return null;
  const four = String.fromCharCode(v.getUint8(84), v.getUint8(85), v.getUint8(86), v.getUint8(87));
  let fmt = null, at = 128;
  if (four === 'DX10') {
    if (buf.byteLength < 148) return null;
    fmt = DXGI[v.getUint32(128, true)] || null;
    at = 148;
  } else if (FOURCC[four]) fmt = FOURCC[four];
  else if ((v.getUint32(80, true) & 0x40) && v.getUint32(88, true) === 32) { // uncompressed RGB(A) with masks
    const r = v.getUint32(92, true);
    fmt = r === 0xff ? 'rgba' : r === 0xff0000 ? 'bgra' : null;
  }
  if (!fmt) return null;
  const bw = Math.ceil(width / 4), bh = Math.ceil(height / 4);
  const size = fmt === 'rgba' || fmt === 'bgra' ? width * height * 4 : bw * bh * (fmt === 'bc1' ? 8 : 16);
  if (buf.byteLength < at + size) return null;
  return { width, height, fmt, at };
}

// BC7 (BPTC): the partition and anchor tables of the format (as in the D3D spec), per mode [subsets, partition bits,
// rotation bits, index-selection bits, colour bits, alpha bits, endpoint p-bits, shared p-bits, index bits, 2nd index bits].
const P2 = [0xcccc,0x8888,0xeeee,0xecc8,0xc880,0xfeec,0xfec8,0xec80,0xc800,0xffec,0xfe80,0xe800,0xffe8,0xff00,0xfff0,0xf000,0xf710,0x008e,0x7100,0x08ce,0x008c,0x7310,0x3100,0x8cce,0x088c,0x3110,0x6666,0x366c,0x17e8,0x0ff0,0x718e,0x399c,0xaaaa,0xf0f0,0x5a5a,0x33cc,0x3c3c,0x55aa,0x9696,0xa55a,0x73ce,0x13c8,0x324c,0x3bdc,0x6996,0xc33c,0x9966,0x0660,0x0272,0x04e4,0x4e40,0x2720,0xc936,0x936c,0x39c6,0x639c,0x9336,0x9cc6,0x817e,0xe718,0xccf0,0x0fcc,0x7744,0xee22];
const P3 = [0xaa685050,0x6a5a5040,0x5a5a4200,0x5450a0a8,0xa5a50000,0xa0a05050,0x5555a0a0,0x5a5a5050,0xaa550000,0xaa555500,0xaaaa5500,0x90909090,0x94949494,0xa4a4a4a4,0xa9a59450,0x2a0a4250,0xa5945040,0x0a425054,0xa5a5a500,0x55a0a0a0,0xa8a85454,0x6a6a4040,0xa4a45000,0x1a1a0500,0x0050a4a4,0xaaa59090,0x14696914,0x69691400,0xa08585a0,0xaa821414,0x50a4a450,0x6a5a0200,0xa9a58000,0x5090a0a8,0xa8a09050,0x24242424,0x00aa5500,0x24924924,0x24499224,0x50a50a50,0x500aa550,0xaaaa4444,0x66660000,0xa5a0a5a0,0x50a050a0,0x69286928,0x44aaaa44,0x66666600,0xaa444444,0x54a854a8,0x95809580,0x96969600,0xa85454a8,0x80959580,0xaa141414,0x96960000,0xaaaa1414,0xa05050a0,0xa0a5a5a0,0x96000000,0x40804080,0xa9a8a9a8,0xaaaaaa44,0x2a4a5254];
const A2 = 'fffffffffffffffff282288f28228822ff6828ff28222ff66268ff22fffff22f', A3a = '33ff83ff88666533338f336a588685ff8f356a8ff3f5ffff3f55585a5a8dfc33', A3b = 'f883ff38fffffff8f8f3f8f83f6affa8f3faa89a6f8f3668f3ffffffffff3ff8';
const BC7 = [[3, 4, 0, 0, 4, 0, 1, 0, 3, 0], [2, 6, 0, 0, 6, 0, 0, 1, 3, 0], [3, 6, 0, 0, 5, 0, 0, 0, 2, 0], [2, 6, 0, 0, 7, 0, 1, 0, 2, 0],
  [1, 0, 2, 1, 5, 6, 0, 0, 2, 3], [1, 0, 2, 0, 7, 8, 0, 0, 2, 2], [1, 0, 0, 0, 7, 7, 1, 0, 4, 0], [2, 6, 0, 0, 5, 5, 1, 0, 2, 0]];
const WEIGHTS = { 2: [0, 21, 43, 64], 3: [0, 9, 18, 27, 37, 46, 55, 64], 4: [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64] };
const bw7 = new Uint32Array(4), ep7 = new Uint8Array(24), pb7 = new Uint8Array(6), ix1 = new Uint8Array(16), ix2 = new Uint8Array(16);
// One BC7 block at byte o of v into px (16 texels, RGBA).
export function bc7Block(v, o, px) {
  for (let i = 0; i < 4; i++) bw7[i] = v.getUint32(o + 4 * i, true);
  let pos = 0;
  const rd = (n) => { const w = pos >>> 5, b = pos & 31; let x = bw7[w] >>> b; if (b + n > 32) x |= bw7[w + 1] << (32 - b); pos += n; return x & ((1 << n) - 1); };
  let mode = 0;
  while (mode < 8 && !rd(1)) mode++;
  if (mode === 8) { px.fill(0); return; } // a reserved mode: black
  const [ns, pbits, rbits, sbits, cb, ab, epb, spb, ib, ib2] = BC7[mode];
  const part = rd(pbits), rot = rd(rbits), isb = rd(sbits), ne = ns * 2;
  for (let c = 0; c < 3; c++) for (let e = 0; e < ne; e++) ep7[e * 4 + c] = rd(cb);
  for (let e = 0; e < ne; e++) ep7[e * 4 + 3] = ab ? rd(ab) : 255;
  if (epb) for (let e = 0; e < ne; e++) pb7[e] = rd(1);
  if (spb) for (let s = 0; s < ns; s++) pb7[2 * s] = pb7[2 * s + 1] = rd(1);
  for (let e = 0; e < ne; e++) for (let c = 0; c < 4; c++) {
    if (c === 3 && !ab) continue;
    let x = ep7[e * 4 + c], n = c === 3 ? ab : cb;
    if (epb || spb) { x = (x << 1) | pb7[e]; n++; }
    ep7[e * 4 + c] = (x << (8 - n)) | (x >> (2 * n - 8));
  }
  const an1 = ns === 2 ? parseInt(A2[part], 16) : ns === 3 ? parseInt(A3a[part], 16) : -1, an2 = ns === 3 ? parseInt(A3b[part], 16) : -1;
  for (let i = 0; i < 16; i++) ix1[i] = rd(ib - (i === 0 || i === an1 || i === an2 ? 1 : 0));
  if (ib2) for (let i = 0; i < 16; i++) ix2[i] = rd(ib2 - (i === 0 ? 1 : 0));
  const wc = WEIGHTS[ib2 && isb ? ib2 : ib], wa = WEIGHTS[ib2 && !isb ? ib2 : ib];
  for (let i = 0; i < 16; i++) {
    const s = ns === 1 ? 0 : ns === 2 ? (P2[part] >>> i) & 1 : (P3[part] >>> (2 * i)) & 3, e0 = s * 8, e1 = s * 8 + 4;
    const ci = ib2 ? (isb ? ix2[i] : ix1[i]) : ix1[i], ai = ib2 ? (isb ? ix1[i] : ix2[i]) : ix1[i];
    const w = wc[ci], u = wa[ai], q = i * 4;
    for (let c = 0; c < 3; c++) px[q + c] = (ep7[e0 + c] * (64 - w) + ep7[e1 + c] * w + 32) >> 6;
    px[q + 3] = (ep7[e0 + 3] * (64 - u) + ep7[e1 + 3] * u + 32) >> 6;
    if (rot) { const t = px[q + 3]; px[q + 3] = px[q + rot - 1]; px[q + rot - 1] = t; }
  }
}

const c565 = (c) => [((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31];

// {width, height, data: Uint8ClampedArray RGBA} or null.
export function decodeDds(buf) {
  const info = ddsInfo(buf);
  if (!info) return null;
  const { width, height, fmt, at } = info;
  const src = new Uint8Array(buf, at), blocks = fmt !== 'rgba' && fmt !== 'bgra';
  const out = blocks && width > 2048 ? null : new Uint8ClampedArray(width * height * 4);
  if (fmt === 'rgba' || fmt === 'bgra') {
    const sw = fmt === 'bgra';
    for (let i = 0; i < width * height * 4; i += 4) {
      out[i] = src[i + (sw ? 2 : 0)]; out[i + 1] = src[i + 1]; out[i + 2] = src[i + (sw ? 0 : 2)]; out[i + 3] = 255;
    }
    return { width, height, data: out };
  }
  // block formats: BC2 and BC3 carry their colour block after 8 bytes of alpha, always in four-colour mode
  const step = fmt === 'bc1' ? 8 : 16, skip = fmt === 'bc2' || fmt === 'bc3' ? 8 : 0, bw = Math.ceil(width / 4), bh = Math.ceil(height / 4);
  const small = width > 2048, ow = small ? bw : width, oh = small ? bh : height, dst = small ? new Uint8ClampedArray(ow * oh * 4) : out;
  const v = new DataView(buf, at), tex = new Uint8Array(64);
  for (let by = 0; by < bh; by++) for (let bx = 0; bx < bw; bx++) {
    const o = (by * bw + bx) * step + skip;
    if (fmt === 'bc7') bc7Block(v, o, tex);
    else {
      const a = v.getUint16(o, true), b = v.getUint16(o + 2, true), bits = v.getUint32(o + 4, true);
      const p0 = c565(a), p1 = c565(b), four = fmt !== 'bc1' || a > b;
      const pal = [p0, p1, four ? p0.map((x, k) => (2 * x + p1[k]) / 3) : p0.map((x, k) => (x + p1[k]) / 2), four ? p0.map((x, k) => (x + 2 * p1[k]) / 3) : [0, 0, 0]];
      for (let t = 0; t < 16; t++) { const p = pal[(bits >>> (2 * t)) & 3]; tex[t * 4] = p[0]; tex[t * 4 + 1] = p[1]; tex[t * 4 + 2] = p[2]; }
    }
    if (small) { // the block's average
      const i = (by * ow + bx) * 4;
      for (let c = 0; c < 3; c++) { let sum = 0; for (let t = 0; t < 16; t++) sum += tex[t * 4 + c]; dst[i + c] = (sum + 8) >> 4; }
      dst[i + 3] = 255;
      continue;
    }
    for (let t = 0; t < 16; t++) {
      const x = bx * 4 + (t & 3), y = by * 4 + (t >> 2);
      if (x >= width || y >= height) continue;
      const i = (y * width + x) * 4;
      dst[i] = tex[t * 4]; dst[i + 1] = tex[t * 4 + 1]; dst[i + 2] = tex[t * 4 + 2]; dst[i + 3] = 255;
    }
  }
  return { width: ow, height: oh, data: dst };
}
