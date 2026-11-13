/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Themes (#/console/themes...): ZhiThemes' Home themes, ported into AniketosHEN, edited here with our own components (themes
// contract D11, 6.1). Routes: #/console/themes (list), .../edit/<name>/<group> (editor), .../assets/<name> (wallpapers, icons,
// fonts, SteamGridDB and motionbgs), .../favourites ★, .../log. Each entry from outside the section shows the disclaimer
// (6.2) unless this device said not to; every page starts with the credit bar. API: /api/v1/themes (docs/remote-api.md).
import { h, icon, clear, row, empty, errorState, skeletonRows } from '../../ui/dom.js';
import { pageHead, sectionLabel, helpNote, mainSwitch } from '../../ui/kit.js';
import { get, post, del, enc } from '../../api.js';
import { on } from '../../sse.js';
import { go } from '../../router.js';
import { toast, toastErr } from '../../ui/toast.js';
import { openSheet, confirmSheet, promptSheet, actionSheet } from '../../ui/sheet.js';
import { t, fmtBytes, fmtDate } from '../../i18n.js';
import { shellRows } from '../shellmenu.js';
import { creditBar, crumb, mark, assetUrl, isVideo, isPicture, sendFile } from './themes/common.js';
import { editorView } from './themes/editor.js';
import { assetsView } from './themes/assets.js';
import { logView } from './themes/extra.js';

const NAME_RE = /^[A-Za-z0-9_][A-Za-z0-9._-]{0,39}$/;
const RESERVED = new Set(['fields', 'log', 'favourites', 'enabled', 'import', 'import-zhithemes', 'rebuild-aniketos', 'web', 'fetch',
  'layout', 'covers', 'games', 'preview', 'avatars']); /* Themes r2: the new first path segments of the API */
const HIDE_KEY = 'ak.themes.disclaimer';

let list = null; // GET /themes
let inside = false;
const listeners = new Set(); // repaint functions of the open page

// --- entry: disclaimer -------------------------------------------------------------------------------

const hidden = () => { try { return localStorage.getItem(HIDE_KEY) === '1'; } catch { return false; } };

async function disclaimer() {
  if (hidden()) return;
  const box = h('input', { type: 'checkbox', id: 'zt-hide' });
  const body = h('div', { class: 'zt-disc' },
    creditBar(),
    h('p', null, t('themes.disclaimer.body')),
    h('label', { class: 'zt-check', for: 'zt-hide' }, box, h('span', { text: t('themes.disclaimer.hide') })));
  const ok = await openSheet({ title: t('themes.disclaimer.title'), body, dismiss: false,
    actions: [{ label: t('themes.disclaimer.continue'), cls: 'primary', value: true }, { label: t('themes.disclaimer.back'), cls: 'outline', value: false }] });
  if (ok && box.checked) { try { localStorage.setItem(HIDE_KEY, '1'); } catch { /* private mode: this visit only */ } }
  if (!ok) go('console');
}

// console.js: every route into the section (the disclaimer once per entry) and every way out of it.
export function themesEnter() {
  if (inside) return;
  inside = true;
  disclaimer();
}
export function themesLeave() { inside = false; }

// --- data -------------------------------------------------------------------------------------------------

let loading = null;
function load() {
  if (!loading) loading = get('/themes').then((d) => { list = d; loading = null; for (const fn of listeners) fn(); return d; },
    (e) => { loading = null; throw e; });
  return loading;
}
on('changed', (d) => { if (d.domain === 'themes' && listeners.size) load().catch(() => {}); });

const statusOf = () => (list && list.status) || null;

// One line: why themes are off, or which one is on.
function statusText(st) {
  if (!st) return t('themes.status.shellui');
  if (st.rescue) return t('themes.status.rescue');
  if (st.zhithemes_running) return t('themes.status.zhithemes');
  if (st.customization === false) return t('themes.status.need_customization');
  if (st.importing) return t('themes.status.importing');
  if (st.error) return t('themes.status.error', { error: st.error });
  if (!st.enabled) return t('themes.status.off');
  // themes.state: active = themes applied now (bool), active_name = the chosen theme, loaded = the one read
  return t('themes.status.on', { name: st.loaded || st.active_name || (list && list.active) || '–' });
}

// The Console > Customize row (subtitle: the active theme or Off).
export function themesRow() {
  const el = row({ ic: 'palette', t: t('console.customize.themes'), s: ' ', tap: () => go('console', 'themes'), end: icon('chev', 'i chev') });
  const s = el.querySelector('.s');
  const paint = () => { s.textContent = !list ? '' : list.enabled && list.active ? list.active : list.enabled === false ? t('common.off') : list.active || ''; };
  paint();
  load().then(paint, () => {});
  return el;
}

// --- list -----------------------------------------------------------------------------------------------

function nameCheck(v) {
  if (!NAME_RE.test(v)) return t('themes.name.rule');
  if (RESERVED.has(v)) return t('themes.name.reserved');
  if (list && list.themes.some((x) => x.name === v)) return t('themes.name.taken');
  return '';
}

const askName = (title, value, ok) => promptSheet({ title, value, ok, max: 40, hint: t('themes.name.rule'), validate: nameCheck });

function download(path) {
  const a = h('a', { href: '/api/v1' + path, download: '' });
  document.body.append(a);
  a.click();
  a.remove();
}

async function act(fn, done) {
  try { const r = await fn(); if (done) toast(done, 'ok'); await load(); return r; } catch (e) { toastErr(e); return null; }
}

// The card's picture: the theme's first picture wallpaper, else the first frame of its first video.
function preview(th) {
  const box = h('div', { class: 'zt-prev', 'aria-hidden': 'true' }, icon('palette'));
  if (!th.wallpapers) return box;
  get('/themes/' + enc(th.name) + '/assets').then((a) => {
    const files = (a.wallpapers || []).map((x) => x.name);
    const pic = files.find(isPicture), vid = files.find(isVideo);
    const v = th.modified;
    if (pic) {
      const img = h('img', { src: assetUrl(th.name, 'wallpapers', pic, v), alt: '', loading: 'lazy', decoding: 'async' });
      img.addEventListener('load', () => box.classList.add('on'), { once: true });
      box.append(img);
    } else if (vid) {
      const video = h('video', { src: assetUrl(th.name, 'wallpapers', vid, v) + '#t=0.5', muted: true, playsInline: true, preload: 'metadata' });
      video.addEventListener('loadeddata', () => box.classList.add('on'), { once: true });
      box.append(video);
    }
  }, () => {});
  return box;
}

async function themeMenu(th) {
  const n = th.name, p = '/themes/' + enc(n);
  const pick = await actionSheet({ title: n, items: [
    !th.active && { value: 'use', icon: 'check', label: t('themes.act.use') },
    { value: 'edit', icon: 'brush', label: t('themes.act.edit') },
    { value: 'assets', icon: 'image', label: t('themes.act.assets') },
    { value: 'dup', icon: 'copy', label: t('themes.act.duplicate') },
    { value: 'rename', icon: 'tag', label: t('themes.act.rename') },
    { value: 'file', icon: 'download', label: t('themes.act.export_file'), sub: n + '.ztheme' },
    { value: 'pack', icon: 'package', label: t('themes.act.export_pack'), sub: t('themes.act.export_pack.sub') },
    { value: 'delete', icon: 'trash', label: t('common.delete'), danger: true, disabled: th.active, sub: th.active ? t('themes.act.delete.active') : null },
  ] });
  if (!pick) return;
  if (pick === 'use') return act(() => post(p + '/use'), t('themes.used', { name: n }));
  if (pick === 'edit') return go('console', 'themes', 'edit', n);
  if (pick === 'assets') return go('console', 'themes', 'assets', n);
  if (pick === 'file') return download(p + '/file');
  if (pick === 'pack') return download(p + '/pack');
  if (pick === 'dup') {
    const to = await askName(t('themes.act.duplicate'), n + '-copy', t('themes.act.duplicate'));
    if (to) act(() => post('/themes', { name: to, from: n }), t('themes.made', { name: to }));
  } else if (pick === 'rename') {
    const to = await askName(t('themes.act.rename'), n, t('themes.act.rename'));
    if (to && to !== n) act(() => post(p + '/rename', { to }), t('themes.renamed', { name: to }));
  } else if (pick === 'delete') {
    if (await confirmSheet({ title: t('themes.delete.title', { name: n }), text: t('themes.delete.text'), ok: t('common.delete'), danger: true }))
      act(() => del(p), t('themes.deleted', { name: n }));
  }
}

function card(th) {
  const meta = [fmtBytes(th.bytes), th.modified ? fmtDate(th.modified) : ''].filter(Boolean).join(' · ');
  const counts = [['wallpapers', 'image'], ['icons', 'grid'], ['fonts', 'file']].filter(([k]) => th[k])
    .map(([k, ic]) => h('span', { class: 'zt-cnt', title: t('themes.kind.' + k) }, icon(ic), h('span', { class: 'mono', text: String(th[k]) })));
  const el = h('div', { class: 'zt-card' + (th.active ? ' on' : ''), role: 'button', tabindex: '0', 'aria-label': th.name },
    preview(th),
    h('div', { class: 'zt-body' },
      h('div', { class: 'zt-top' }, h('p', { class: 'nm', text: th.name }),
        th.active ? h('span', { class: 'badge solid', text: t('themes.active') }) : null,
        th.readable === false ? h('span', { class: 'badge bad', text: t('themes.unreadable') }) : null),
      h('p', { class: 'meta', text: meta }),
      counts.length ? h('div', { class: 'zt-cnts' }, counts) : null),
    h('div', { class: 'zt-acts' },
      th.active ? null : h('button', { class: 'btn tonal sm', type: 'button', onclick: (e) => { e.stopPropagation(); act(() => post('/themes/' + enc(th.name) + '/use'), t('themes.used', { name: th.name })); } }, icon('check'), t('themes.act.use')),
      h('button', { class: 'btn outline sm', type: 'button', onclick: (e) => { e.stopPropagation(); go('console', 'themes', 'edit', th.name); } }, icon('brush'), t('themes.act.edit')),
      h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.act.more'), title: t('themes.act.more'), onclick: (e) => { e.stopPropagation(); themeMenu(th); } }, icon('dots'))));
  el.addEventListener('click', () => themeMenu(th));
  el.addEventListener('keydown', (e) => { if ((e.key === 'Enter' || e.key === ' ') && e.target === el) { e.preventDefault(); themeMenu(th); } });
  return el;
}

// Import: a .ztheme text or a pack (.zip, also Zhi's packs saved as .ztheme); a name that exists asks to replace it.
function importer(progress) {
  const input = h('input', { type: 'file', accept: '.ztheme,.zip,.txt,.js', class: 'sr', onchange: () => { const f = input.files[0]; input.value = ''; if (f) send(f, false); } });
  async function send(file, replace) {
    const bar = h('i'), label = h('span', { class: 'ell', text: t('themes.import.sending', { name: file.name }) });
    const job = sendFile('POST', '/themes/import', file, replace ? { 'X-Replace': '1' } : null, (f) => { bar.style.transform = `scaleX(${f})`; });
    clear(progress, h('div', { class: 'zt-upl' }, icon('upload'), label,
      h('button', { class: 'btn ghost sm', type: 'button', onclick: () => job.abort() }, t('common.cancel')), h('div', { class: 'prog' }, bar)));
    try {
      const r = await job;
      clear(progress);
      const rep = r.report || {};
      toast(t('themes.import.done', { name: r.name, files: rep.files || 0 }), 'ok', 4200);
      if (rep.unsafe || rep.clamped || rep.failed) toast(t('themes.import.notes', { unsafe: rep.unsafe || 0, clamped: rep.clamped || 0, failed: rep.failed || 0 }), '', 5200);
      await load();
    } catch (e) {
      clear(progress);
      if (e.code === 'aborted') return;
      if (e.code === 'exists' && !replace) {
        const name = (e.detail && e.detail.name) || file.name;
        if (await confirmSheet({ title: t('themes.import.replace.title'), text: t('themes.import.replace.text', { name }), ok: t('common.replace'), danger: true })) send(file, true);
        return;
      }
      toastErr(e);
    }
  }
  return input;
}

function listPage() {
  const head = pageHead({ title: t('themes.title'), sub: ' ' });
  const lead = head.querySelector('.lead');
  const sw = mainSwitch({ label: t('themes.enable'), sub: ' ', on: false, onToggle: async (next, b) => {
    b.setAttribute('aria-checked', String(next));
    try { const st = await post('/themes/enabled', { on: next }); if (list) list.status = st; toast(next ? t('themes.enabled.on') : t('themes.enabled.off'), 'ok'); }
    catch (e) { b.setAttribute('aria-checked', String(!next)); toastErr(e); }
    load().catch(() => {});
  } });
  const note = h('div');
  const cards = h('div', null, skeletonRows(3, false));
  const progress = h('div');
  const input = importer(progress);
  const newTheme = async () => {
    const name = await askName(t('themes.act.new'), '', t('themes.act.new'));
    if (!name) return;
    if (await act(() => post('/themes', { name }), t('themes.made', { name }))) go('console', 'themes', 'edit', name);
  };
  const tools = h('div', { class: 'zt-tools' },
    h('button', { class: 'btn primary', type: 'button', onclick: newTheme }, icon('plus'), t('themes.act.new')),
    h('label', { class: 'btn outline', role: 'button', tabindex: '0', onclick: (e) => { e.preventDefault(); input.click(); },
      onkeydown: (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); input.click(); } } }, icon('upload'), t('themes.act.import')), input);
  const opRow = (ic, label, sub, path, ok, confirm) => row({ ic, t: label, s: sub, end: icon('chev', 'i chev'), tap: async () => {
    if (confirm && !(await confirmSheet(confirm))) return;
    act(() => post(path), ok);
  } });
  const more = h('div', { class: 'list' },
    opRow('download', t('themes.zhithemes.import'), t('themes.zhithemes.import.sub'), '/themes/import-zhithemes', t('themes.zhithemes.import.ok')),
    opRow('refresh', t('themes.rebuild'), t('themes.rebuild.sub'), '/themes/rebuild-aniketos', t('themes.rebuild.ok'),
      { title: t('themes.rebuild'), text: t('themes.rebuild.confirm'), ok: t('themes.rebuild.go') }),
    row({ ic: 'layers', t: t('themes.layout.title'), s: t('themes.layout.sub'), tap: () => go('console', 'themes', 'layout'), end: icon('chev', 'i chev') }),
    row({ ic: 'image', t: t('themes.page.pictures'), s: t('themes.pic.sub'), tap: () => go('console', 'themes', 'pictures'), end: icon('chev', 'i chev') }),
    row({ ic: 'scroll', t: t('themes.log'), s: t('themes.log.sub'), tap: () => go('console', 'themes', 'log'), end: icon('chev', 'i chev') }));
  // our rows carry the mark after their title: Import from ZhiThemes, Rebuild, the layout manager (tabs and game order are ours)
  for (const r of [...more.children].slice(0, 3)) r.querySelector('.t').append(' ', mark());

  const paint = () => {
    if (!list) return;
    const st = statusOf();
    lead.textContent = statusText(st);
    sw.sw.setAttribute('aria-checked', String(!!(st ? st.enabled : list.enabled)));
    sw.querySelector('.s').textContent = t('themes.enable.sub');
    sw.classList.toggle('dis', !st || st.customization === false || !!st.rescue || !!st.zhithemes_running);
    clear(note, !st ? helpNote(t('themes.status.shellui.help'))
      : st.customization === false ? helpNote(t('themes.status.need_customization')) : null);
    const items = list.themes || [];
    clear(cards, items.length ? h('div', { class: 'zt-cards' }, items.map(card))
      : h('div', { class: 'list' }, empty('palette', t('themes.empty'), t('themes.empty.text'))));
  };
  const box = h('div', null, crumb(t('tab.console'), () => go('console')), creditBar(), head, sw, note,
    systemAppsRow(),
    h('div', { class: 'section' }, sectionLabel(t('themes.yours')), tools, progress, cards),
    h('div', { class: 'section' }, sectionLabel(t('themes.more')), more));
  register(box, paint);
  paint();
  load().catch((e) => clear(cards, h('div', { class: 'list' }, errorState(e, () => load().catch(() => {})))));
  return box;
}

// F9 (themes contract r2 7.9): the Shell Menu's "theme the system apps" switch, found by its option id, labelled by the site.
// The Shell Menu names rows by their OptionId number (shell_menu/state.inc: new ids only go at the end, so it stays put).
const OPTION_THEMES_SYSTEM_APPS = '190'; // OptionId::ThemesSystemApps
function systemAppsRow() {
  const holder = h('div');
  const rows = shellRows(['themes'], { base: ['console', 'sm'], pick: (r) => r.type === 'toggle' && String(r.id || '').split('.')[0] === OPTION_THEMES_SYSTEM_APPS, ic: () => 'layers' });
  const relabel = () => {
    for (const tt of rows.querySelectorAll('.row .t')) {
      if (tt.dataset.zt) continue;
      tt.dataset.zt = '1';
      tt.textContent = t('themes.system_apps').replace(/\s*\u2605\s*$/, ''); // the text ends with the mark; drawn as our mark span
      tt.append(' ', mark());
    }
  };
  relabel();
  new MutationObserver(relabel).observe(rows, { childList: true, subtree: true });
  return clear(holder, rows);
}

// A page's repaint runs while it is on screen; it drops out once the page is gone.
function register(box, paint) {
  const fn = () => { if (!box.isConnected && box.dataset.seen) { listeners.delete(fn); return; } if (box.isConnected) box.dataset.seen = '1'; paint(); };
  listeners.add(fn);
}

// --- routes -----------------------------------------------------------------------------------------------

// The personal pages (layout manager, pictures) edit the active theme's look fields that go with them.
function personalPage(page, sub) {
  const holder = h('div', null, skeletonRows(4, false));
  const show = (d) => {
    const name = d.active || (d.themes && d.themes[0] && d.themes[0].name);
    if (!name) { clear(holder, crumb(t('themes.title'), () => go('console', 'themes')), creditBar(), h('div', { class: 'list' }, empty('palette', t('themes.empty'), t('themes.layout.no_theme')))); return; }
    clear(holder, editorView(name, page, sub, { standalone: true }));
  };
  if (list) show(list); else load().then(show, (e) => clear(holder, h('div', { class: 'list' }, errorState(e, () => go('console', 'themes')))));
  return holder;
}

export function themesView(arg) {
  const [what, name, group, sub] = String(arg || '').split('/');
  if (what === 'edit' && name) return editorView(name, group || '', sub || '');
  if (what === 'assets' && name) return assetsView(name);
  if (what === 'favourites') return personalPage('layout', 'favourites'); /* Themes r2: favourites moved into the layout manager */
  if (what === 'layout') return personalPage('layout', name || '');
  if (what === 'pictures') return personalPage('pictures', '');
  if (what === 'log') return logView();
  return listPage();
}

