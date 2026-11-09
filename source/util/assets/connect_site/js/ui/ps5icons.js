// The PS5's own icons, read from the console at run time (docs/remote-api.md "System icons"): its icon font
// (GET /system/font, private-use glyphs like the clock F876) and its icon set (GET /system/icons/{name}, SVG/PNG:
// controller keys, trophy grades). Nothing of Sony's ships with the site; whatever the console lacks falls back.
import { h, icon } from './dom.js';
import { t } from '../i18n.js';

const FAMILY = 'PS5 Glyphs';
export const iconUrl = (name) => '/api/v1/system/icons/' + name;

// Controller keys the system text shows but the font file lacks: the same key from the icon set.
const KEYS = {
  F880: 'face_circle', F881: 'face_cross', F882: 'face_square', F883: 'face_triangle',
  F884: 'arrow_up', F885: 'arrow_down', F886: 'arrow_left', F887: 'arrow_right',
  F888: 'l1', F889: 'l2', F88A: 'l3', F88B: 'r1', F88C: 'r2', F88D: 'r3', F88E: 'create', F88F: 'options',
  F8B9: 'analog_stick_l', F8BA: 'analog_stick_r',
};
const GRADES = { platinum: 'trophy_platinum', gold: 'trophy_gold', silver: 'trophy_silver', bronze: 'trophy_bronze' }; // the server maps these per firmware

const isPua = (c) => c >= 0xe000 && c <= 0xf8ff;
const hex = (c) => c.toString(16).toUpperCase().padStart(4, '0');

// "F881", "U+F881", "0xf881", "" or the character itself -> "F881"; '' when it is none of these.
export function normCode(v) {
  const s = String(v == null ? '' : v).trim();
  if ([...s].length === 1 && isPua(s.codePointAt(0))) return hex(s.codePointAt(0));
  const m = /^(?:u\+|0x|\\u)?([0-9a-f]{4})$/i.exec(s);
  return m && isPua(parseInt(m[1], 16)) ? m[1].toUpperCase() : '';
}

// Private-use code points a TrueType/OpenType cmap maps (formats 4 and 12).
export function puaCodes(buf) {
  const v = new DataView(buf), out = new Set();
  const n = v.getUint16(4);
  let cmap = -1;
  for (let i = 0; i < n; i++) if (v.getUint32(12 + 16 * i) === 0x636d6170) cmap = v.getUint32(12 + 16 * i + 8);
  if (cmap < 0) return out;
  const subs = v.getUint16(cmap + 2);
  for (let i = 0; i < subs; i++) {
    const s = cmap + v.getUint32(cmap + 4 + 8 * i + 4), fmt = v.getUint16(s);
    const add = (a, b) => { for (let c = Math.max(a, 0xe000); c <= Math.min(b, 0xf8ff); c++) out.add(c); };
    if (fmt === 4) {
      const seg = v.getUint16(s + 6) / 2;
      for (let k = 0; k < seg; k++) {
        const end = v.getUint16(s + 14 + 2 * k), start = v.getUint16(s + 16 + 2 * seg + 2 * k);
        if (start !== 0xffff) add(start, end);
      }
    } else if (fmt === 12) {
      const groups = v.getUint32(s + 12);
      for (let k = 0; k < groups; k++) add(v.getUint32(s + 16 + 12 * k), v.getUint32(s + 20 + 12 * k));
    }
  }
  return out;
}

let fontJob = null;
// {family, codes: Set of "F876"...} once the console's font is in, null when it cannot load (old site, no file, offline).
export function loadFont() {
  fontJob ||= (async () => {
    try {
      const res = await fetch('/api/v1/system/font', { credentials: 'same-origin' });
      if (!res.ok) return null;
      const buf = await res.arrayBuffer();
      const face = new FontFace(FAMILY, buf);
      await face.load();
      document.fonts.add(face);
      return { family: FAMILY, codes: new Set([...puaCodes(buf)].map(hex)) };
    } catch { return null; }
  })();
  return fontJob;
}

// Every glyph this page can draw: the font's and the controller keys, sorted by code.
export async function glyphCodes() {
  const f = await loadFont();
  return [...new Set([...(f ? f.codes : []), ...Object.keys(KEYS)])].sort();
}

// A span that draws a PS5 glyph: the console's key picture or font glyph, else the code as text.
export function glyph(code, cls = '') {
  const c = normCode(code);
  const el = h('span', { class: 'p5g' + (cls ? ' ' + cls : ''), title: c ? 'U+' + c : '', 'aria-label': c ? t('glyph.one', { code: c }) : t('glyph.no_glyph') });
  if (!c) return el;
  const asText = () => { el.classList.add('code'); el.replaceChildren(c); };
  const asFont = () => loadFont().then((f) => {
    if (f && f.codes.has(c)) el.replaceChildren(String.fromCodePoint(parseInt(c, 16)));
    else asText();
  });
  if (KEYS[c]) {
    const img = h('img', { src: iconUrl('controller_key_' + KEYS[c]), alt: '', decoding: 'async' });
    img.addEventListener('error', asFont, { once: true });
    el.append(img);
  } else asFont();
  return el;
}

// The console's trophy cup for a grade; falls back to the site's tinted trophy icon.
export function gradeIcon(grade) {
  const name = GRADES[grade];
  if (!name) return icon('trophy');
  const img = h('img', { class: 'p5grade', src: iconUrl(name), alt: '', decoding: 'async', loading: 'lazy' });
  img.addEventListener('error', () => img.replaceWith(icon('trophy')), { once: true });
  return img;
}

// Own look (css/* belongs to the site's theme owner): glyph box and grade cup sizes.
document.head.append(h('style', { text: `
.p5g{display:inline-flex;align-items:center;justify-content:center;width:1.25em;height:1.25em;font-family:"${FAMILY}";font-style:normal;line-height:1;vertical-align:-.2em;color:inherit}
.p5g img{width:100%;height:100%;object-fit:contain}
.p5g.code{width:auto;font:600 .7em/1 var(--mono);color:var(--muted-fg);letter-spacing:.02em}
img.p5grade{width:1.125rem;height:1.125rem;object-fit:contain;flex-shrink:0}
.meta img.p5grade{width:1rem;height:1rem}` }));
