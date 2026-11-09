// Tiny DOM helpers. Text from the console always goes in as textContent, never as HTML.
import { icon } from './icons.js';
import { t, fmtBytes } from '../i18n.js';

export { icon, fmtBytes };

export function h(tag, props, ...kids) {
  const el = document.createElement(tag);
  if (props) {
    for (const [k, v] of Object.entries(props)) {
      if (v == null || v === false) continue;
      if (k === 'class') el.className = v;
      else if (k === 'text') el.textContent = v;
      else if (k.startsWith('on')) el.addEventListener(k.slice(2), v);
      else if (k === 'style' && typeof v === 'object') Object.assign(el.style, v);
      else if (k in el && typeof v !== 'string') el[k] = v;
      else el.setAttribute(k, v === true ? '' : v);
    }
  }
  append(el, kids);
  return el;
}

function append(el, kids) {
  for (const k of kids) {
    if (k == null || k === false) continue;
    if (Array.isArray(k)) append(el, k);
    else el.append(k instanceof Node ? k : String(k));
  }
}

export const $ = (sel, root = document) => root.querySelector(sel);

export function clear(el, ...kids) {
  el.replaceChildren();
  append(el, kids);
  return el;
}

// A list row. opts: {t, s, d, ic, img, end, tap, cls, attrs}; img = icon picture URL (falls back to the ic glyph).
// Tappable rows are div[role=button], so a switch or button can sit inside them.
export function row(o) {
  const el = h('div', { class: 'row' + (o.tap ? ' tap' : '') + (o.cls ? ' ' + o.cls : ''), role: o.tap ? 'button' : null, tabindex: o.tap ? '0' : null, ...(o.attrs || {}) },
    o.lead || null,
    o.img || o.ic ? h('span', { class: 'ic' }, o.img ? leadImg(o.img, o.ic) : icon(o.ic)) : null,
    h('span', { class: 'tx' },
      h('span', { class: 't', text: o.t }),
      o.s ? h('span', { class: 's', text: o.s }) : null,
      o.d ? h('span', { class: 'd', text: o.d }) : null),
    o.end != null ? h('span', { class: 'end' }, o.end) : null);
  if (el.querySelector(':scope>.end>.v')) wrapWatch.observe(el);
  if (o.tap) {
    el.addEventListener('click', (e) => { if (!e.target.closest('button,a,input,.handle') || e.target === el) o.tap(e); });
    el.addEventListener('keydown', (e) => { if ((e.key === 'Enter' || e.key === ' ') && e.target === el) { e.preventDefault(); o.tap(e); } });
  }
  return el;
}

// A value row whose value dropped under the label (components.css) gets .wr, which lines the value up with the text.
const wrapWatch = new ResizeObserver((entries) => {
  for (const { target: r } of entries) {
    const tx = r.querySelector(':scope>.tx'), end = r.querySelector(':scope>.end');
    r.classList.remove('wr'); // measure the natural layout, then mark it
    r.classList.toggle('wr', end.offsetTop >= tx.offsetTop + tx.offsetHeight - 1);
  }
});

function leadImg(src, fallback) {
  const img = h('img', { src, alt: '', loading: 'lazy', decoding: 'async' });
  img.addEventListener('error', () => img.replaceWith(icon(fallback || 'file')), { once: true });
  return img;
}

// Material 3 switch: the thumb grows and slides when on (no icon in it).
export function switchEl(on, onToggle, label) {
  const b = h('button', { class: 'sw', type: 'button', role: 'switch', 'aria-checked': String(!!on), 'aria-label': label || t('common.toggle') },
    h('span', { class: 'th' }));
  b.addEventListener('click', (e) => { e.stopPropagation(); onToggle(b.getAttribute('aria-checked') !== 'true', b); });
  return b;
}
export const setSwitch = (b, on) => b.setAttribute('aria-checked', String(!!on));

export function skeletonRows(n = 5, withSwitch = true) {
  return h('div', { class: 'list', 'aria-busy': 'true' },
    Array.from({ length: n }, (_, i) => h('div', { class: 'row' },
      h('span', { class: 'sk box' }),
      h('span', { class: 'tx' }, h('span', { class: 'sk ln', style: { width: 40 + ((i * 17) % 40) + '%' } }), h('span', { class: 'sk ln2' })),
      withSwitch ? h('span', { class: 'sk sw' }) : null)));
}

export function empty(ic, title, text, action) {
  return h('div', { class: 'empty' }, icon(ic), h('p', { class: 't', text: title }), text ? h('p', { text }) : null, action || null);
}

export function errorState(err, retry) {
  const offline = err && (err.code === 'shellui_unavailable' || err.code === 'shellui_timeout');
  return empty(offline ? 'tv' : 'alert',
    offline ? t('errors.state.busy_title') : t('errors.state.load_failed'),
    offline ? t('errors.state.busy_text') : (err && err.message) || t('common.something_wrong'),
    retry ? h('button', { class: 'btn outline', type: 'button', onclick: retry }, icon('refresh'), t('common.try_again')) : null);
}

export function fmtClock(s) {
  s = Math.max(0, Math.floor(s));
  const d = Math.floor(s / 86400), hh = Math.floor(s / 3600) % 24, m = Math.floor(s / 60) % 60, x = s % 60;
  const p = (v) => String(v).padStart(2, '0');
  return (d ? d + 'd ' : '') + p(hh) + ':' + p(m) + ':' + p(x);
}

export function debounce(fn, ms) {
  let t;
  return (...a) => { clearTimeout(t); t = setTimeout(() => fn(...a), ms); };
}

export async function copyText(text) {
  try { await navigator.clipboard.writeText(text); return true; } catch { /* http: no clipboard API */ }
  const ta = h('textarea', { style: { position: 'fixed', opacity: '0' } });
  ta.value = text;
  document.body.append(ta);
  ta.select();
  let ok = false;
  try { ok = document.execCommand('copy'); } catch { ok = false; }
  ta.remove();
  return ok;
}
