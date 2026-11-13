/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Themes editor: one row per field with our controls by type (themes contract R1 6.1, r2 7.3): switch, slider + number
// (clamped to the catalog range), colour (ui/colour.js; Zhi's focus R/G/B fields as one colour), choice, text, file from the
// theme's assets, and Zhi's icon window for the *Icon fields. Reset to stock per field; a value the console refused (400
// invalid_value) is marked on its row. Labels: themes.f.<key> (English from Zhi's FIELDS_EN), hints: themes.hint.<key>.
import { h, icon, clear, row, switchEl, setSwitch } from '../../../ui/dom.js';
import { openSheet, chooseSheet, promptSheet } from '../../../ui/sheet.js';
import { colourSheet } from '../../../ui/colour.js';
import { toastErr } from '../../../ui/toast.js';
import { t, has, fmtNum } from '../../../i18n.js';
import { go } from '../../../router.js';
import { withMark, fieldLabel, assetUrl, isVideo, isPicture } from './common.js';
import { ed, field, valueOf, savedOf, stockOf, isSet, setValue, setValues, loadAssets, assetsChanged, notify } from './state.js';
import { RGB_KEY, ICON_KEY } from './pages.js';
import { pickIcon, iconValue, TAB_DEFAULT } from './icons.js';

const same = (a, b) => String(a) === String(b);
export function step(f) {
  const span = (f.max - f.min) || 1;
  const decimals = [f.stock, valueOf(f.key)].some((x) => typeof x === 'number' && !Number.isInteger(x));
  return span <= 3 ? 0.01 : span <= 30 || decimals ? 0.1 : 1;
}
const fmtVal = (f, v) => (typeof v === 'number' ? fmtNum(v, { maximumFractionDigits: step(f) < 1 ? 2 : 0 }) : v === '' ? t('themes.ed.empty') : String(v));
const hex2 = (n) => Math.max(0, Math.min(255, Math.round(Number(n) || 0))).toString(16).padStart(2, '0');

// Zhi's focus colours: focusLineR/G/B (0-255) shown as one #rrggbb.
const rgbBase = (key) => key.slice(0, -1);
const rgbHex = (base) => '#' + hex2(valueOf(base + 'R')) + hex2(valueOf(base + 'G')) + hex2(valueOf(base + 'B'));
const changed = (key) => ed.pending.has(key) || (RGB_KEY.test(key) && ['G', 'B'].some((c) => ed.pending.has(rgbBase(key) + c)));

function hint(f) {
  const stock = f.type === 'num' || f.type === 'bool' || f.type === 'choice' || f.stock !== '' ? fmtVal(f, f.stock) : t('themes.ed.empty');
  const parts = [];
  if (has('themes.hint.' + f.key)) parts.push(t('themes.hint.' + f.key));
  parts.push(f.key + ' · ' + t('themes.ed.stock', { value: RGB_KEY.test(f.key) ? '#' + hex2(stockOf(rgbBase(f.key) + 'R')) + hex2(stockOf(rgbBase(f.key) + 'G')) + hex2(stockOf(rgbBase(f.key) + 'B')) : stock })
    + (changed(f.key) ? ' · ' + t('themes.ed.changed') : ''));
  return parts.join('\n');
}

function resetBtn(f) {
  const keys = RGB_KEY.test(f.key) ? ['R', 'G', 'B'].map((c) => rgbBase(f.key) + c) : [f.key];
  if (!keys.some((k) => isSet(k) && !same(valueOf(k), stockOf(k)))) return null;
  return h('button', { class: 'btn ghost icon sm zt-reset', type: 'button', 'aria-label': t('themes.ed.reset'), title: t('themes.ed.reset'),
    onclick: (e) => { e.stopPropagation(); setValues(Object.fromEntries(keys.map((k) => [k, null]))); } }, icon('restart'));
}

function fileSheet(f, current, assets) {
  const kind = f.asset;
  const files = ((assets && assets[kind]) || []).filter((x) => kind !== 'wallpapers' || isPicture(x.name) || isVideo(x.name));
  const list = h('div', { class: 'list opts zt-files', role: 'radiogroup' });
  let closeFn;
  const opt = (value, label, thumb) => h('button', { class: 'row tap', type: 'button', role: 'radio', 'aria-checked': String(value === current), onclick: () => closeFn(value) },
    thumb || h('span', { class: 'ic' }, icon(value ? 'file' : 'xcircle')),
    h('span', { class: 'tx' }, h('span', { class: 't', text: label })), icon('check', 'i chk'));
  list.append(opt('', t('themes.ed.file.none')));
  for (const x of files) {
    const src = assetUrl(ed.name, kind, x.name, x.modified);
    const thumb = kind === 'avatars' || isPicture(x.name) ? h('span', { class: 'zt-fthumb' }, h('img', { src, alt: '', loading: 'lazy' }))
      : isVideo(x.name) ? h('span', { class: 'zt-fthumb' }, h('video', { src: src + '#t=0.5', muted: true, preload: 'metadata', playsInline: true })) : null;
    list.append(opt(x.name, x.name, thumb));
  }
  if (current && !files.some((x) => x.name === current)) list.append(opt(current, current + ' · ' + t('themes.ed.file.missing')));
  const extra = kind === 'avatars'
    ? h('button', { class: 'btn outline block', type: 'button', style: { marginTop: '1rem' }, onclick: () => closeFn('\u0000maker') }, icon('user'), t('themes.avatar.make'))
    : h('button', { class: 'btn outline block', type: 'button', style: { marginTop: '1rem' }, onclick: () => { closeFn(undefined); go('console', 'themes', 'assets', ed.name); } },
      icon('upload'), t('themes.ed.file.manage'));
  return openSheet({ title: fieldLabel(f.key), text: kind === 'avatars' ? t('themes.ed.file.avatars') : t('themes.kind.' + kind), body: h('div', null, list, extra), onOpen: (c) => { closeFn = c; } });
}

const CHOICE_LABEL = { both: 'themes.ed.battery.both', icon: 'themes.ed.battery.icon', text: 'themes.ed.battery.text', inside: 'themes.ed.battery.inside',
  left: 'themes.ed.align.left', center: 'themes.ed.align.center', right: 'themes.ed.align.right' };
const choiceLabel = (c) => (c === '' ? t('themes.ed.choice.default') : CHOICE_LABEL[c] && has(CHOICE_LABEL[c]) ? t(CHOICE_LABEL[c]) : c);

// One field row. opts.compact = the preview's side panel (shorter hint).
export function fieldRow(f, opts = {}) {
  const title = opts.title ? withMark(opts.title, f.ours) : withMark(fieldLabel(RGB_KEY.test(f.key) ? rgbBase(f.key) : f.key), f.ours); // r3-tabs: a live tab name
  const v = valueOf(f.key);
  const sub = opts.compact ? f.key : hint(f);
  const base = { t: '', s: sub, attrs: { 'data-key': f.key } };
  let el;
  if (RGB_KEY.test(f.key)) {
    const b = rgbBase(f.key), hex = rgbHex(b);
    el = row({ ...base, end: [h('span', { class: 'v mono', text: hex.toUpperCase() }), h('span', { class: 'swatch', style: { background: hex } })], tap: async () => {
      const next = await colourSheet(fieldLabel(b), hex);
      if (next) setValues({ [b + 'R']: parseInt(next.slice(1, 3), 16), [b + 'G']: parseInt(next.slice(3, 5), 16), [b + 'B']: parseInt(next.slice(5, 7), 16) });
    } });
  } else if (f.type === 'bool') {
    const sw = switchEl(!!v, (next, btn) => { setSwitch(btn, next); setValue(f.key, next); }, fieldLabel(f.key));
    el = row({ ...base, tap: () => sw.click(), end: sw });
  } else if (f.type === 'num') {
    const min = Number(f.min), max = Number(f.max), st = step(f);
    const out = h('input', { class: 'zt-num mono', type: 'number', min: String(min), max: String(max), step: String(st), 'aria-label': fieldLabel(f.key), inputmode: 'decimal' });
    const rng = h('input', { type: 'range', min: String(min), max: String(max), step: String(st), 'aria-label': fieldLabel(f.key) });
    out.value = String(v); rng.value = String(v);
    const pct = () => rng.style.setProperty('--p', (rng.value - min) / (max - min || 1));
    pct();
    let started = false;
    rng.addEventListener('input', () => { out.value = rng.value; pct(); setValue(f.key, Number(rng.value), { undo: !started, soft: true }); started = true; });
    rng.addEventListener('change', () => { started = false; notify(); });
    out.addEventListener('change', () => {
      const n = Number(out.value);
      if (out.value === '' || !Number.isFinite(n)) { out.value = String(valueOf(f.key)); return; }
      setValue(f.key, Math.min(max, Math.max(min, n)));
    });
    el = h('div', { class: 'row stack slide', 'data-key': f.key },
      h('span', { class: 'tx' }, h('span', { class: 't' }), h('span', { class: 's mono', text: sub })),
      h('div', { class: 'end' }, h('div', { class: 'rng' }, rng, out)));
  } else if (f.type === 'color') {
    const hex = String(v || '');
    const sw = h('span', { class: 'swatch' + (hex ? '' : ' none'), style: { background: hex ? hex.slice(0, 7) : 'transparent' } });
    el = row({ ...base, end: [h('span', { class: 'v mono', text: hex ? hex.toUpperCase() : t('themes.ed.empty') }), sw], tap: async () => {
      const next = await colourSheet(fieldLabel(f.key), hex ? hex.slice(0, 7) : '#ffffff');
      if (next) setValue(f.key, hex.length === 9 ? next + hex.slice(7) : next); // keeps an #rrggbbaa alpha
    } });
  } else if (f.type === 'choice') {
    el = row({ ...base, end: [h('span', { class: 'v', text: choiceLabel(v) }), icon('chev', 'i chev')], tap: async () => {
      const next = await chooseSheet({ title: fieldLabel(f.key), value: v, options: (f.choices || []).map((c) => ({ value: c, label: choiceLabel(c) })) });
      if (next !== undefined) setValue(f.key, next);
    } });
  } else if (ICON_KEY.test(f.key)) { // before File: these are File (Icons) in the catalog but also take system icon names
    const shown = iconValue(ed.name, v, 24, 'currentColor', TAB_DEFAULT[f.key] || (/^(powerBtn|trophyBtn|padInfo|search|settings)Icon$/.test(f.key) ? f.key.replace(/Icon$/, '') : ''));
    el = row({ ...base, end: [shown ? h('span', { class: 'zt-ivbox' }, shown) : null, h('span', { class: 'v', text: v || t('themes.ed.icon.default') }), icon('chev', 'i chev')], tap: async () => {
      let assets = null;
      try { assets = await loadAssets(); } catch (e) { toastErr(e); }
      const next = await pickIcon({ title: fieldLabel(f.key), value: v || '', theme: ed.name, assets, pads: /^tabsGroup(Left|Right)$/.test(f.key), onUploaded: assetsChanged, key: f.key });
      if (next !== undefined) setValue(f.key, next);
    } });
  } else if (f.type === 'file') {
    const pic = f.asset === 'avatars' && v ? h('span', { class: 'zt-fthumb' }, h('img', { src: assetUrl(ed.name, 'avatars', v), alt: '' })) : null;
    el = row({ ...base, end: [pic, h('span', { class: 'v', text: v || t('themes.ed.file.none') }), icon('chev', 'i chev')], tap: async () => {
      let assets = null;
      try { assets = await loadAssets(); } catch (e) { toastErr(e); }
      const next = await fileSheet(f, v || '', assets);
      if (next === '\u0000maker') { const { openAvatarMaker } = await import('./avatar.js'); openAvatarMaker(); return; }
      if (next !== undefined) setValue(f.key, next);
    } });
  } else { // text
    el = row({ ...base, end: [h('span', { class: 'v', text: v || t('themes.ed.empty') }), icon('chev', 'i chev')], tap: async () => {
      const next = await promptSheet({ title: fieldLabel(f.key), value: String(v || ''), max: 80, hint: t('themes.ed.text.hint'),
        validate: (x) => (/['\\]/.test(x) ? t('themes.ed.text.quote') : /[\u0000-\u001f\u007f]/.test(x) ? t('themes.ed.text.quote') : new TextEncoder().encode(x).length > 80 ? t('themes.ed.text.long') : '') });
      if (next !== undefined) setValue(f.key, next);
    } });
  }
  el.classList.add('zt-f');
  if (changed(f.key)) el.classList.add('zt-chg');
  clear(el.querySelector('.t'), title, resetBtn(f) || '');
  const s = el.querySelector('.s');
  if (s) s.classList.add('mono');
  const bad = ed.invalid.get(f.key) || (RGB_KEY.test(f.key) && ['G', 'B'].map((c) => ed.invalid.get(rgbBase(f.key) + c)).find(Boolean));
  if (bad) { el.classList.add('zt-bad'); el.querySelector('.tx').append(h('span', { class: 'd zt-err', text: bad })); }
  return el;
}

// Rows of a key list (unknown/unsupported keys left out), in a list box.
export function fieldList(keys) {
  const list = keys.map(field).filter((f) => f && f.supported && !f.personal);
  return list.length ? h('div', { class: 'list' }, list.map((f) => fieldRow(f))) : null;
}
export { savedOf };
