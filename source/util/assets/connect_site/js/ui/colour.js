// Colour picker sheet: hue / saturation / brightness sliders + presets. Returns "#rrggbb" or undefined.
import { h } from './dom.js';
import { openSheet } from './sheet.js';
import { t } from '../i18n.js';

export function hexToHsv(hex) {
  const n = parseInt((hex || '#ffffff').slice(1), 16);
  const r = (n >> 16 & 255) / 255, g = (n >> 8 & 255) / 255, b = (n & 255) / 255;
  const max = Math.max(r, g, b), d = max - Math.min(r, g, b);
  let hue = 0;
  if (d) hue = max === r ? ((g - b) / d) % 6 : max === g ? (b - r) / d + 2 : (r - g) / d + 4;
  return [Math.round((hue * 60 + 360) % 360), Math.round(max ? (d / max) * 100 : 0), Math.round(max * 100)];
}

export function hsvToHex(hh, s, v) {
  s /= 100; v /= 100;
  const f = (n) => { const k = (n + hh / 60) % 6; return v - v * s * Math.max(0, Math.min(k, 4 - k, 1)); };
  return '#' + [f(5), f(3), f(1)].map((x) => Math.round(x * 255).toString(16).padStart(2, '0')).join('');
}

const PRESETS = ['#ffffff', '#ff3b30', '#ff9500', '#ffcc00', '#34c759', '#00c7be', '#0a84ff', '#5e5ce6', '#bf5af2', '#ff2d55'];

export function colourSheet(title, hex) {
  let [hu, sa, va] = hexToHsv(hex);
  const preview = h('div', { style: { height: '4rem', borderRadius: '.75rem', border: '1px solid var(--input)', transition: 'background-color .1s' } });
  const code = h('p', { class: 'mono', style: { textAlign: 'center', margin: '.5rem 0 .25rem', fontSize: '.875rem' } });
  const mk = (label, max, val, cls, set) => {
    const out = h('output');
    const r = h('input', { type: 'range', min: '0', max: String(max), step: '1', class: cls || null, 'aria-label': label });
    r.value = String(val);
    const upd = () => { set(Number(r.value)); out.textContent = r.value; r.style.setProperty('--p', r.value / max); paint(); };
    r.addEventListener('input', upd);
    return { el: h('div', null, h('p', { class: 's muted', style: { fontSize: '.875rem', marginTop: '.625rem' }, text: label }), h('div', { class: 'rng' }, r, out)), r, upd };
  };
  let S = null, V = null;
  const H = mk(t('colour.hue'), 360, hu, 'hue', (v) => { hu = v; });
  S = mk(t('colour.saturation'), 100, sa, 'grad', (v) => { sa = v; });
  V = mk(t('colour.brightness'), 100, va, 'grad', (v) => { va = v; });
  function paint() {
    const c = hsvToHex(hu, sa, va);
    preview.style.backgroundColor = c;
    code.textContent = c.toUpperCase();
    if (S && V) {
      S.r.style.setProperty('--track', `linear-gradient(90deg,${hsvToHex(hu, 0, va)},${hsvToHex(hu, 100, va)})`);
      V.r.style.setProperty('--track', `linear-gradient(90deg,#000,${hsvToHex(hu, sa, 100)})`);
    }
  }
  const presets = h('div', { style: { display: 'flex', flexWrap: 'wrap', gap: '.5rem', marginTop: '.875rem' } },
    PRESETS.map((c) => h('button', { type: 'button', class: 'swatch', style: { background: c, width: '2.125rem', height: '2.125rem' }, 'aria-label': c, onclick: () => {
      [hu, sa, va] = hexToHsv(c);
      H.r.value = hu; S.r.value = sa; V.r.value = va;
      H.upd(); S.upd(); V.upd();
    } })));
  [H, S, V].forEach((x) => x.upd());
  return openSheet({
    title, body: h('div', null, preview, code, H.el, S.el, V.el, presets),
    actions: [
      { label: t('colour.apply'), cls: 'primary', onclick: (close) => close(hsvToHex(hu, sa, va)) },
      { label: t('common.cancel'), cls: 'outline', value: undefined },
    ],
  });
}
