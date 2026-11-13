/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Folder mosaics made in the browser (themes contract r2 D25; Zhi's foldMosaic, foldArc, foldGlyph, foldDrawText,
// foldDarker): a 512x512 PNG, a 2x2 grid of the first three games and the folder symbol (or "+N"), on the folder's colour.
// Uploaded to the covers library as covers/folders/mosaic_<hash>.png; the Home shows the first game's icon until then.
import { appIconUrl, sendFile } from './common.js';
import { mosaicName, folderColour, folderAlpha } from './layoutdata.js';

function darker(hex) {
  const m = /^#?([0-9a-f]{6})$/i.exec(hex || '');
  if (!m) return '#0d1424';
  const n = parseInt(m[1], 16);
  return 'rgb(' + [(n >> 16) & 255, (n >> 8) & 255, n & 255].map((v) => Math.round(v * 0.4)).join(',') + ')';
}
function arc(cx, cy, rx, ry, a0, a1, s = []) {
  for (let i = 0; i <= 24; i++) { const a = (a0 + (a1 - a0) * i / 24) * Math.PI / 180; s.push([cx + rx * Math.cos(a), cy + ry * Math.sin(a)]); }
  return s;
}
// "+N" as round-capped strokes on a 0.6 x 1 box (Zhi draws the same on the console)
function glyph(ch) {
  return {
    '+': [[[0.3, 0.2], [0.3, 0.8]], [[0, 0.5], [0.6, 0.5]]], 0: [arc(0.3, 0.5, 0.3, 0.5, 0, 360)], 1: [[[0.1, 0.18], [0.34, 0], [0.34, 1]]],
    2: [arc(0.3, 0.29, 0.29, 0.29, 195, 380).concat([[0, 1], [0.6, 1]])], 3: [arc(0.3, 0.26, 0.27, 0.24, 200, 450), arc(0.3, 0.74, 0.3, 0.26, 270, 520)],
    4: [[[0.46, 1], [0.46, 0], [0, 0.68], [0.62, 0.68]]], 5: [arc(0.3, 0.68, 0.3, 0.32, 215, 510, [[0.56, 0], [0.1, 0]])],
    6: [arc(0.32, 0.5, 0.28, 0.5, 300, 160), arc(0.3, 0.7, 0.28, 0.3, 180, 540)], 7: [[[0, 0], [0.6, 0], [0.18, 1]]],
    8: [arc(0.3, 0.25, 0.24, 0.25, 0, 360), arc(0.3, 0.73, 0.29, 0.27, 0, 360)], 9: [arc(0.3, 0.3, 0.28, 0.3, 0, 360), arc(0.28, 0.5, 0.3, 0.5, 0, 140, [[0.58, 0.3]])],
  }[ch] || [];
}
function drawText(x, text, cx, cy, hgt) {
  const adv = 0.78, width = (text.length * adv - 0.18) * hgt;
  x.save();
  x.strokeStyle = '#ffffff'; x.lineWidth = 0.15 * hgt; x.lineCap = 'round'; x.lineJoin = 'round';
  [...text].forEach((ch, i) => {
    const ox = cx - width / 2 + i * adv * hgt, oy = cy - hgt / 2;
    for (const st of glyph(ch)) { x.beginPath(); st.forEach((p, k) => (k ? x.lineTo : x.moveTo).call(x, ox + p[0] * hgt, oy + p[1] * hgt)); x.stroke(); }
  });
  x.restore();
}
const loadImg = (src) => new Promise((ok) => { const im = new Image(); im.onload = () => ok(im); im.onerror = () => ok(null); im.src = src; });

// The mosaic of folder f as a PNG Blob.
export async function mosaicBlob(f, colourDef, alphaDef) {
  const S = 512, P = 28, G = 20, Q = (S - 2 * P - G) / 2;
  const c = document.createElement('canvas');
  c.width = c.height = S;
  const x = c.getContext('2d');
  const rr = (l, tp, w, hh, r) => { x.beginPath(); x.moveTo(l + r, tp); x.arcTo(l + w, tp, l + w, tp + hh, r); x.arcTo(l + w, tp + hh, l, tp + hh, r); x.arcTo(l, tp + hh, l, tp, r); x.arcTo(l, tp, l + w, tp, r); x.closePath(); };
  const col = folderColour(f, colourDef);
  const bg = x.createLinearGradient(0, 0, S, S);
  bg.addColorStop(0, col); bg.addColorStop(1, darker(col));
  x.globalAlpha = folderAlpha(f, alphaDef);
  x.fillStyle = bg; x.fillRect(0, 0, S, S);
  x.globalAlpha = 1;
  const ids = f.titles.slice(0, 3);
  const imgs = await Promise.all(ids.map((id) => loadImg(appIconUrl(id))));
  const slot = (k) => [P + (k % 2) * (Q + G), P + Math.floor(k / 2) * (Q + G)];
  const mark = Math.min(ids.length, 3);
  for (let k = 0; k < 4; k++) {
    const [l, tp] = slot(k), im = imgs[k];
    x.save(); rr(l, tp, Q, Q, 22); x.clip();
    if (im) x.drawImage(im, l, tp, Q, Q); else { x.fillStyle = 'rgba(255,255,255,0.08)'; x.fillRect(l, tp, Q, Q); }
    x.restore();
    if (k === 3 && f.titles.length > 3) drawText(x, '+' + (f.titles.length - 3), l + Q / 2, tp + Q / 2, Q * 0.24);
    else if (k === mark) {
      const w = Q * 0.62, hh = w * 0.74, ll = l + (Q - w) / 2, tt = tp + (Q - hh) / 2 + 4;
      x.fillStyle = '#ffffff';
      rr(ll, tt, w * 0.42, hh * 0.3, 8); x.fill();
      rr(ll, tt + hh * 0.14, w, hh * 0.86, 10); x.fill();
    }
  }
  return new Promise((ok, no) => c.toBlob((b) => (b ? ok(b) : no(new Error('canvas'))), 'image/png'));
}

// Make and upload the mosaic of f unless the library has it; -> its file name.
export async function ensureMosaic(f, colourDef, alphaDef, have) {
  const name = mosaicName(f, colourDef, alphaDef);
  if (have && have.has(name)) return name;
  const blob = await mosaicBlob(f, colourDef, alphaDef);
  await sendFile('PUT', '/themes/covers/folders/' + encodeURIComponent(name), new File([blob], name, { type: 'image/png' }), { 'X-Replace': '1' }, null);
  if (have) have.add(name);
  return name;
}
