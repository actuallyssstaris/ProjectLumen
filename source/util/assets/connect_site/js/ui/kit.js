// Pixel / Material You building blocks for the tabs (CSS in components.css). API posted in notes CHAT.md [W1->W2].
import { h, icon, row, switchEl, setSwitch } from './dom.js';
import { chooseSheet } from './sheet.js';
import { getTheme, setTheme } from '../theme.js';
import { t, LOCALES, picked, consoleLang, setLang } from '../i18n.js';

const SVG = 'http://www.w3.org/2000/svg';

export function pageHead({ title, sub, acts }) {
  return h('div', { class: 'ph' },
    h('div', { class: 'tx' }, h('h1', { class: 'h1', text: title }), sub ? h('p', { class: 'lead', text: sub }) : null),
    acts ? h('div', { class: 'acts' }, acts) : null);
}

// Front view of a PS5 standing up: two plates around the black core. Constant markup.
export function consoleArt() {
  const s = document.createElementNS(SVG, 'svg');
  s.setAttribute('class', 'art-ps5');
  s.setAttribute('viewBox', '0 0 100 100');
  s.setAttribute('aria-hidden', 'true');
  const plate = 'M44 6H34C24 6 20 14 22 26c2 14 6 20 6 32 0 14-4 22-2 30 1 4 4 6 8 6h10Z';
  s.innerHTML =
    '<rect x="36" y="95" width="28" height="3" rx="1.5" fill="var(--art-line)"/>' +
    '<rect x="42" y="9" width="16" height="84" rx="4" fill="var(--art-core)"/>' +
    '<path d="M50 16v68" stroke="var(--art-line)" stroke-width="1" stroke-linecap="round" opacity=".6"/>' +
    `<path d="${plate}" fill="var(--art-plate)" stroke="var(--art-line)" stroke-width="1.2"/>` +
    `<path d="${plate}" transform="matrix(-1 0 0 1 100 0)" fill="var(--art-plate)" stroke="var(--art-line)" stroke-width="1.2"/>`;
  return s;
}

// A TV on its stand: the PS5 question card slides up on the screen and Allow glows. Monochrome, animated in sheets.css
// (transform/opacity only). Constant markup; one approval sheet at a time, so the clip id is unique.
export function screenArt() {
  const s = document.createElementNS(SVG, 'svg');
  s.setAttribute('class', 'art-tv');
  s.setAttribute('viewBox', '0 0 160 124');
  s.setAttribute('aria-hidden', 'true');
  const tile = (x) => `<rect x="${x}" y="24" width="14" height="14" rx="3.5"/>`;
  s.innerHTML =
    '<clipPath id="art-tv-scr"><rect x="11" y="11" width="138" height="82" rx="5"/></clipPath>' +
    '<path class="stand" d="M70 98h20l4 15H66Z"/><rect class="stand" x="52" y="112" width="56" height="4" rx="2"/>' +
    '<rect class="bezel" x="6" y="6" width="148" height="92" rx="10"/>' +
    '<rect class="screen" x="11" y="11" width="138" height="82" rx="5"/>' +
    '<g clip-path="url(#art-tv-scr)">' +
      `<g class="home">${[22, 40, 58, 76, 94, 112, 130].map(tile).join('')}<rect x="22" y="46" width="44" height="4" rx="2"/></g>` +
      '<g class="dlg">' +
        '<rect class="card" x="34" y="38" width="92" height="50" rx="8"/>' +
        '<rect class="txt" x="44" y="48" width="56" height="5" rx="2.5"/><rect class="txt" x="44" y="57" width="38" height="4" rx="2" opacity=".6"/>' +
        '<rect class="no" x="44" y="69" width="34" height="11" rx="5.5"/>' +
        '<rect class="glow" x="80" y="67" width="38" height="15" rx="7.5"/>' +
        '<rect class="yes" x="82" y="69" width="34" height="11" rx="5.5"/>' +
      '</g>' +
    '</g>';
  return s;
}

export function heroCard({ art, title, text } = {}) {
  return h('div', { class: 'herocard' },
    h('div', { class: 'art' }, art || consoleArt()),
    title ? h('h2', { class: 't', text: title }) : null,
    text ? h('p', { class: 's', text }) : null);
}

// Primary toggle in a tinted pill row; the whole pill toggles. el.sw is the switch.
export function mainSwitch({ label, sub, on, onToggle, disabled }) {
  const sw = switchEl(on, (next, b) => onToggle(next, b), label);
  const el = h('div', { class: 'mainsw' + (on ? ' on' : '') + (disabled ? ' dis' : '') },
    h('span', { class: 'tx' }, h('span', { class: 't', text: label }), sub ? h('span', { class: 's', text: sub }) : null), sw);
  el.addEventListener('click', (e) => { if (!e.target.closest('button')) sw.click(); });
  // keep the pill tint in step with the switch, whoever changes it
  new MutationObserver(() => el.classList.toggle('on', sw.getAttribute('aria-checked') === 'true')).observe(sw, { attributes: true, attributeFilter: ['aria-checked'] });
  if (disabled) sw.disabled = true;
  el.sw = sw;
  return el;
}

export const sectionLabel = (text) => h('p', { class: 'hdr', text });

// items: {ic, t, s} | Node; ic = icon name shown before the text (no numbers).
export const stepIcon = (ic) => h('span', { class: 'si' }, icon(ic || 'chev'));
export function steps(items) {
  return h('ol', { class: 'steps' }, items.map((it) => h('li', null, stepIcon(it.ic),
    it instanceof Node ? h('div', null, it)
      : h('div', null, h('span', { class: 't', text: it.t }), it.s ? h('span', { class: 's', text: it.s }) : null))));
}

export const helpNote = (...kids) => h('div', { class: 'help' }, icon('info'), h('p', null, ...kids));

// items: [{id, label, icon?}]; icon sits before the label, no slot without one.
export function segmented({ items, value, label, onChange }) {
  const el = h('div', { class: 'seg', role: 'tablist', 'aria-label': label || null },
    items.map((it) => h('button', { type: 'button', role: 'tab', 'data-s': it.id, 'aria-selected': String(it.id === value), onclick: () => { el.set(it.id); if (onChange) onChange(it.id); } },
      it.icon ? icon(it.icon) : null, h('span', { text: it.label }))));
  el.set = (id) => { for (const b of el.children) b.setAttribute('aria-selected', String(b.dataset.s === id)); };
  return el;
}

// One console summary tile. meter = 0..1 fills the bar.
export function statTile({ icon: ic, k, v, unit, sub, meter, hot }) {
  return h('div', { class: 'stat' },
    h('p', { class: 'k' }, ic ? icon(ic) : null, h('span', { class: 'ell', text: k })),
    h('p', { class: 'n' }, v == null ? '–' : String(v), unit ? h('small', { text: unit }) : null),
    sub ? h('p', { class: 'sub', text: sub }) : null,
    meter != null ? h('div', { class: 'meter' + (hot ? ' hot' : '') }, h('i', { style: { transform: `scaleX(${Math.max(0, Math.min(1, meter))})` } })) : null);
}

const THEMES = () => [{ value: 'system', label: t('about.theme.system'), sub: t('about.theme.system.sub') }, { value: 'light', label: t('about.theme.light') }, { value: 'dark', label: t('about.theme.dark') }];
const themeName = () => THEMES().find((x) => x.value === getTheme()).label;

// "Appearance" row for Settings/About.
export function themeRow() {
  const v = h('span', { class: 'v', text: themeName() });
  return row({
    ic: 'sun', t: t('about.theme'), end: [v, icon('chev', 'i chev')],
    tap: async () => {
      const th = await chooseSheet({ title: t('about.theme'), options: THEMES(), value: getTheme() });
      if (th) { setTheme(th); v.textContent = themeName(); }
    },
  });
}

// "Language" row for Settings/About: automatic (the console's language) or one of the site's languages, per browser.
export function languageRow() {
  const auto = consoleLang() ? t('about.lang.auto.console', { lang: LOCALES[consoleLang()] }) : t('about.lang.auto.browser');
  const cur = picked();
  return row({
    ic: 'globe', t: t('about.lang'), end: [h('span', { class: 'v', text: cur ? LOCALES[cur] : t('about.lang.auto') }), icon('chev', 'i chev')],
    tap: async () => {
      const l = await chooseSheet({ title: t('about.lang'), value: cur || 'auto',
        options: [{ value: 'auto', label: t('about.lang.auto'), sub: auto }, ...Object.entries(LOCALES).map(([value, label]) => ({ value, label }))] });
      if (l !== undefined && l !== (cur || 'auto')) setLang(l === 'auto' ? '' : l);
    },
  });
}

export { setSwitch };

// Square artwork for a row (package, trophy set, trophy): shimmer until it loads, the icon glyph when there is none.
export function thumb(src, ic, cls = '') {
  const box = h('span', { class: 'art thumb' + (cls ? ' ' + cls : '') + (src ? ' sk' : ' none') });
  const fallback = () => { box.classList.remove('sk'); box.classList.add('none'); box.replaceChildren(icon(ic)); };
  if (!src) { fallback(); return box; }
  const img = h('img', { src, alt: '', loading: 'lazy', decoding: 'async' });
  const shown = () => { box.classList.remove('sk'); img.classList.add('on'); };
  if (img.complete && img.naturalWidth) shown(); // cached: no shimmer flash on a redraw
  else img.addEventListener('load', shown, { once: true });
  img.addEventListener('error', fallback, { once: true });
  box.append(img);
  return box;
}
