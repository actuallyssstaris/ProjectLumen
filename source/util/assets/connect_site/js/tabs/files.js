// Files: browse the PS5's storage, upload, download, copy, move, rename, delete, search. The console enforces the rules
// (only /data and USB / extended storage are written, the System root is read-only, nothing is ever overwritten);
// this page mirrors them so a refused action is never offered.
// Route: #/files/<console path segments>, "#/files/%2F" for the System root. Desktop: drives and places | list | details of the
// open file; phones: one column. Desktop clicks: a click opens (a folder, or a file in the details panel), the checkbox,
// Ctrl/Cmd+click, Shift+click and Space select, a double click or Enter opens the full preview.
import { h, icon, clear, empty, errorState, copyText, debounce } from '../ui/dom.js';
import { t, fmtDate, fmtNum } from '../i18n.js';
import { get, enc } from '../api.js';
import { go } from '../router.js';
import { on } from '../sse.js';
import { toast, toastErr } from '../ui/toast.js';
import { actionSheet, chooseSheet, openSheet, promptSheet } from '../ui/sheet.js';
import { pageHead, segmented } from '../ui/kit.js';
import { fi, kindOf, ext, fmtBytes } from './files/kinds.js';
import { base, parent, join, fileUrl, nameError, mountTray, transfer, remove, simple, uploadFiles, download, asked, zip, unzip } from './files/ops.js';
import { pickFolder, rootOf } from './files/picker.js';
import { media, details, fullPreview } from './files/preview.js';
import { editText } from './files/edit.js';
import { openMenu, closeMenu } from './files/menu.js';
import { mountWall, mountMe } from './files/backdrop.js';
import { PLACES } from './files/places.js';

const pref = (k, d) => { try { return localStorage.getItem('files.' + k) ?? d; } catch { return d; } };
const keep = (k, v) => { try { localStorage.setItem('files.' + k, v); } catch { /* private window */ } };
const wide = () => matchMedia('(min-width:900px)').matches;
const roomy = matchMedia('(min-width:1280px)'); // the details panel sits beside the list from here; below, it floats over the list (css)
const MAC = /Mac|iP(hone|ad)/.test(navigator.platform);
const MOD = MAC ? '⌘' : 'Ctrl+';
const DEL = MAC ? '⌘⌫' : 'Del'; // a MacBook's "delete" key is Backspace
const readOnly = () => toast(t('files.err.read_only'), 'err');

const st = {
  roots: [], path: '', data: null, sel: new Set(), anchor: '', focus: '', clip: null, search: null, seq: 0, pending: '',
  view: pref('view', 'list'), sort: pref('sort', 'name'), desc: pref('desc', '0') === '1', hidden: pref('hidden', '0') === '1',
  open: '', panel: true, selecting: false, stats: new Map(),
  there: new Map(), // folder -> names in it, for the folders that hold places
};
const ui = {};

// --- helpers ----------------------------------------------------------------------------------------------------------

const segs = (p) => (p === '/' ? ['/'] : p.split('/').filter(Boolean));
const nav = (p) => go('files', ...segs(p));
const rootNow = () => rootOf(st.roots, st.path);
// Writable = inside a writable root and not the root itself (the console refuses both otherwise).
const canWriteIn = (dir) => { const r = rootOf(st.roots, dir); return !!r && r.writable; };
const canChange = (p) => { const r = rootOf(st.roots, p); return !!r && r.writable && p !== r.path; };
const dirWritable = () => (st.data ? st.data.writable : canWriteIn(st.path));
const shown = () => (st.search ? st.search.results || [] : sorted(st.data ? st.data.entries : []));
const byPath = (p) => shown().find((e) => e.path === p);
const selected = () => shown().filter((e) => st.sel.has(e.path));
// What a shortcut or the details panel acts on: the ticked entries, else the open / focused one.
const acting = () => { const s = selected(), e = s.length ? null : byPath(st.open || st.focus); return e ? [e] : s; };
const word = (label) => (label.startsWith('files.') ? t(label) : label);

function sorted(list) {
  const kind = (e) => kindOf(e).label;
  const cmp = { name: () => 0, size: (a, b) => a.size - b.size, date: (a, b) => a.mtime - b.mtime, kind: (a, b) => kind(a).localeCompare(kind(b)) }[st.sort] || (() => 0);
  const name = (a, b) => a.name.localeCompare(b.name, undefined, { numeric: true, sensitivity: 'base' });
  return [...list].sort((a, b) => (a.type === 'dir') !== (b.type === 'dir') ? (a.type === 'dir' ? -1 : 1) : (st.desc ? -1 : 1) * (cmp(a, b) || name(a, b)));
}

function driveIcon(r) { return fi(r.kind === 'usb' ? 'usb' : r.kind === 'ext' ? 'sdcard' : r.kind === 'system' ? 'settings' : 'disk'); }
const usage = (r) => (r.total ? Math.max(0, Math.min(1, 1 - r.free / r.total)) : 0);
// "4 folders, 1 file"; "Empty" for none.
function count(list) {
  const dirs = list.filter((e) => e.type === 'dir').length, files = list.length - dirs;
  return [dirs ? t('files.n_dirs', { n: dirs }) : '', files ? t('files.n_files', { n: files }) : ''].filter(Boolean).join(', ') || t('files.none');
}
const lockBadge = () => h('span', { class: 'fm-lock', title: t('files.read_only') }, icon('lock'), h('span', { text: t('files.read_only') }));

// --- places -----------------------------------------------------------------------------------------------------------

// A place under a writable drive shows only when its folder is on the console; unknown (not listed yet, or the
// listing failed) keeps it. Read-only system places always show.
function placeGroups() {
  return PLACES.map((g) => ({ title: word(g.title), items: g.items.filter((pl) => {
    if (!rootOf(st.roots, pl.path)) return false;
    if (!canChange(pl.path)) return true;
    const names = st.there.get(parent(pl.path));
    return !names || names.has(base(pl.path));
  }) })).filter((g) => g.items.length);
}

// One quiet listing per folder that holds places: a plain get, so it never asks for approval on the TV.
// shortcut: a place created or removed elsewhere shows after its folder is opened or the page reconnects, re-list on "changed" if that matters
async function checkPlaces() {
  const dirs = new Set(PLACES.flatMap((g) => g.items).filter((pl) => canChange(pl.path)).map((pl) => parent(pl.path)));
  const todo = [...dirs].filter((d) => !st.there.has(d));
  if (!todo.length) return;
  await Promise.all(todo.map(async (dir) => {
    try {
      const d = await get('/files/list?path=' + enc(dir) + '&hidden=1');
      if (!d.truncated) st.there.set(dir, new Set(d.entries.map((e) => e.name)));
    } catch (e) { if (e.code === 'not_found') st.there.set(dir, new Set()); }
  }));
  paintDrives();
}

// --- loading ----------------------------------------------------------------------------------------------------------

// the console names its drives in English
function rootLabel(r) {
  const n = r.id.replace(/\D+/, '');
  return r.kind === 'internal' ? t('apps.loc.internal') : r.kind === 'usb' ? t('files.root.usb', { n })
    : r.kind === 'ext' ? t('apps.loc.external') + ' ' + n : r.kind === 'system' ? t('files.root.system') : r.label;
}

async function loadRoots() {
  try { st.roots = (await get('/files/roots')).map((r) => ({ ...r, label: rootLabel(r) })); } catch (e) { if (!st.roots.length) { clear(ui.drives, errorState(e, loadRoots)); return; } }
  paintChrome();
  checkPlaces();
}

const galleryAt = (p) => PLACES.flatMap((g) => g.items).find((pl) => pl.ext && pl.path === p);
// a gallery place that is already open lists its files again (after "Folders")
const goPlace = (pl) => (pl.ext && pl.path === st.path ? runSearch('', pl.ext) : nav(pl.path));
const flat = () => !!(st.search && st.search.flat); // a gallery: files of many folders shown as one folder
const grid = () => st.view === 'grid' || flat();

async function load(p, quiet) {
  const mine = ++st.seq;
  if (p !== st.path) { st.sel.clear(); st.focus = ''; st.anchor = ''; st.open = ''; st.search = null; ui.q.value = ''; ui.mq.value = ''; }
  st.path = p;
  paintChrome();
  if (!quiet || !st.data) skeleton();
  try {
    const d = await asked(() => get('/files/list?path=' + enc(p) + '&hidden=' + (st.hidden ? 1 : 0)));
    if (mine !== st.seq) return;
    for (const e of d.entries) e.path = join(d.path, e.name);
    st.data = d;
    // a listing without hidden files says nothing about the dot names: those keep what the quiet check saw
    if (st.there.has(d.path) && !d.truncated) st.there.set(d.path, new Set([...d.entries.map((e) => e.name), ...(st.hidden ? [] : [...st.there.get(d.path)].filter((n) => n[0] === '.'))]));
    if (d.path !== st.path) st.path = d.path;
    const have = new Set(d.entries.map((e) => e.path));
    for (const s of [...st.sel]) if (!have.has(s)) st.sel.delete(s);
    if (st.open && !have.has(st.open)) st.open = '';
    if (st.pending && have.has(st.pending)) { st.sel = new Set([st.pending]); st.focus = st.anchor = st.pending; st.open = ''; st.panel = true; }
    st.pending = '';
    paintChrome();
    const pl = !quiet && galleryAt(st.path);
    if (pl) runSearch('', pl.ext);
    else if (!st.search) paintList(quiet);
  } catch (e) {
    if (mine !== st.seq) return;
    st.data = null;
    paintChrome();
    clear(ui.body, h('div', { class: 'fm-state' }, errorState(e, () => load(p))));
    paintSel();
  }
}

const refresh = () => { load(st.path, true); loadRoots(); };
const refetch = debounce(() => { if (ui.root.classList.contains('on')) refresh(); }, 400);

function skeleton() {
  clear(ui.body, h('div', { class: 'fm-list', 'aria-busy': 'true' }, Array.from({ length: 9 }, (_, i) => h('div', { class: 'fm-r sk-r' },
    h('span'), h('span', { class: 'ic' }, h('span', { class: 'sk box' })),
    h('span', { class: 'nm' }, h('span', { class: 'sk ln', style: { width: 30 + ((i * 17) % 45) + '%' } }), h('span', { class: 'sk ln2' }))))));
}

// --- chrome: drives, crumbs, toolbar, banner --------------------------------------------------------------------------

const meter = (r) => h('span', { class: 'meter' + (usage(r) > 0.9 ? ' hot' : '') }, h('i', { style: { transform: `scaleX(${usage(r)})` } }));
const lockMark = () => [icon('lock', 'i lk'), h('span', { class: 'sr', text: t('files.read_only') })];

function paintDrives() {
  const cur = rootNow();
  const drive = (r) => h('button', { class: 'fm-drive' + (r === cur ? ' on' : ''), type: 'button', title: r.path, 'data-drop': r.writable ? r.path : null, onclick: () => nav(r.path) },
    driveIcon(r),
    h('span', { class: 'tx' },
      h('span', { class: 't' }, h('span', { class: 'ell', text: r.label }), r.writable ? null : lockMark()),
      r.total ? [meter(r), h('span', { class: 's', text: t('files.free_of', { free: fmtBytes(r.free), total: fmtBytes(r.total) }) })] : null));
  const place = (pl) => h('button', { class: 'fm-place' + (st.path === pl.path ? ' on' : ''), type: 'button', title: pl.path, 'data-drop': canWriteIn(pl.path) ? pl.path : null, onclick: () => goPlace(pl) },
    fi(pl.icon), h('span', { class: 'ell', text: word(pl.label) }), canWriteIn(pl.path) ? null : lockMark());
  const scroll = ui.drives.scrollTop;
  clear(ui.drives, h('p', { class: 'fm-sh', text: t('files.drives') }), st.roots.map(drive),
    placeGroups().map((g) => [h('p', { class: 'fm-sh', text: g.title }), g.items.map(place)]));
  ui.drives.scrollTop = scroll;
  // phones: drive chips, under them the current drive's space; the places open from the button beside the title
  clear(ui.chips, st.roots.map((r) => h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(r === cur), onclick: () => nav(r.path) },
    driveIcon(r), h('span', { text: r.label }), r.writable ? null : lockMark())));
  ui.placesBtn.hidden = !st.roots.length;
  clear(ui.usage, cur && cur.total ? [meter(cur), h('span', { class: 'mono', text: t('files.free_of', { free: fmtBytes(cur.free), total: fmtBytes(cur.total) }) })] : null);
}

// Phones: the places as a sheet (the sidebar is desktop only).
function placesSheet() {
  let close;
  const row = (pl) => h('button', { class: 'row tap' + (st.path === pl.path ? ' on' : ''), type: 'button', onclick: () => { close(); goPlace(pl); } },
    h('span', { class: 'ic' }, fi(pl.icon)),
    h('span', { class: 'tx' }, h('span', { class: 't', text: word(pl.label) }), h('span', { class: 's mono', text: pl.path })),
    canWriteIn(pl.path) ? null : lockMark());
  openSheet({ title: t('files.places'), onOpen: (c) => { close = c; },
    body: h('div', { class: 'fm-places' }, placeGroups().map((g) => [h('p', { class: 'fm-sh', text: g.title }), h('div', { class: 'list' }, g.items.map(row))])) });
}

function paintChrome() {
  paintDrives();
  const r = rootNow();
  const list = [];
  let p = r ? r.path : '/';
  list.push([r ? r.label : '/', p]);
  for (const part of st.path.slice(p === '/' ? 1 : p.length).split('/').filter(Boolean)) { p = join(p, part); list.push([part, p]); }
  const goTo = (path) => { if (st.search) clearSearch(); nav(path); };
  const last = list.length - 1;
  const crumbs = list.map(([label, path], i) => h('span', { class: 'sg' + (i === last ? ' last' : ''), 'data-i': i }, i ? icon('chev', 'i sep') : null,
    h('button', { type: 'button', class: 'cr' + (i === last ? ' on' : ''), title: path, 'data-drop': canWriteIn(path) && !(r && path === '/' && r.path === '/') ? path : null,
      'aria-current': i === last ? 'page' : null, onclick: () => goTo(path) },
    i === 0 ? driveIcon(r || { kind: 'system' }) : null, h('span', { text: label }))));
  // the folders in between fold into "…" when the path is too long (fitCrumbs); the menu lists the folded ones
  const folded = () => list.filter((_, i) => ui.crumbs.querySelector(`.sg[data-i="${i}"]`).hidden);
  crumbs.splice(1, 0, h('span', { class: 'sg dots', hidden: true }, icon('chev', 'i sep'),
    h('button', { type: 'button', class: 'cr', 'aria-label': t('files.path.more'), title: t('files.path.more'), 'aria-haspopup': 'menu', onclick: async (ev) => {
      if (wide()) { const b = ev.currentTarget.getBoundingClientRect(); return openMenu(b.left, b.bottom + 4, folded().map(([label, path]) => ({ ic: 'folder', label, run: () => goTo(path) }))); }
      const path = await actionSheet({ title: t('files.path.more'), text: st.path, items: folded().map(([label, path]) => ({ label, value: path, sub: path })) });
      if (path) goTo(path);
    } }, h('span', { text: '…' }))));
  const atRoot = !r || st.path === r.path;
  clear(ui.crumbs, h('button', { class: 'btn ghost icon sm upb', type: 'button', disabled: atRoot || null, 'aria-label': t('files.up'), title: t('files.up') + ' (Backspace)', onclick: up }, fi('up')),
    h('nav', { class: 'path', 'aria-label': t('files.path') }, crumbs),
    dirWritable() ? null : lockBadge(),
    h('button', { class: 'btn ghost icon sm cp', type: 'button', 'aria-label': t('files.copy_path'), title: t('files.copy_path'),
      onclick: async () => toast((await copyText(st.path)) ? t('files.path_copied') : t('common.copy_failed'), 'ok') }, icon('link')));
  fitCrumbs();
  const sys = r && r.kind === 'system';
  ui.note.hidden = dirWritable() || !st.data;
  clear(ui.note, icon('lock'), h('div', null, h('b', { text: sys ? t('files.ro.system') : t('files.ro.title') }), h('span', { text: sys ? t('files.ro.system.text') : t('files.ro.text') })));
  ui.note.classList.toggle('sys', !!sys);
  paintSel();
}

// Fold the middle of the path until it fits: the drive and the current folder always stay; once nothing is left
// to fold, the drive shows its icon only, then the current folder shortens with "…" (css).
function fitCrumbs() {
  const path = ui.crumbs.querySelector('.path');
  if (!path) return;
  const mid = [...path.querySelectorAll('.sg:not(.dots)')].slice(1, -1);
  const dots = path.querySelector('.dots');
  for (const s of mid) s.hidden = false;
  dots.hidden = true;
  path.classList.remove('tight');
  path.classList.add('meas'); // while measuring nothing shrinks
  for (let i = 0; i < mid.length && path.scrollWidth > path.clientWidth + 1; i++) { mid[i].hidden = true; dots.hidden = false; }
  path.classList.toggle('tight', path.scrollWidth > path.clientWidth + 1);
  path.classList.remove('meas');
}

function up() {
  const r = rootNow();
  if (r && st.path !== r.path) nav(parent(st.path));
}

// --- list -------------------------------------------------------------------------------------------------------------

function sub(e) {
  if (st.search && !flat()) return [parent(e.path), e.type === 'file' ? fmtBytes(e.size) : null].filter(Boolean).join(' · ');
  return [e.type === 'file' ? fmtBytes(e.size) : null, fmtDate(e.mtime)].filter(Boolean).join(' · ');
}

// The picture of a tile: the PS5 keeps a small JPEG of every capture (HDR ones only as JXR, which no browser shows:
// those fall back to the icon); other pictures show themselves while they are small.
function thumbOf(e, k) {
  if (/^\/user\/av_contents\/(photo|video)\//.test(e.path)) return k.preview === 'image' || k.preview === 'video' ? '/user/av_contents/thumbnails' + e.path.slice(17) + '.jpeg' : '';
  return k.preview === 'image' && e.size < 8 * 1024 * 1024 ? e.path : '';
}

function lead(e) {
  const k = kindOf(e), src = (grid() || !wide()) && thumbOf(e, k);
  if (src) {
    const img = h('img', { src: fileUrl(src, true), alt: '', loading: 'lazy', decoding: 'async' });
    img.addEventListener('error', () => img.replaceWith(fi(k.ic)), { once: true });
    return img;
  }
  return fi(k.ic);
}

function rowEl(e) {
  const on = st.sel.has(e.path), k = kindOf(e);
  return h('div', { class: 'fm-r k-' + k.k + (st.clip && st.clip.mode === 'cut' && st.clip.paths.includes(e.path) ? ' cut' : ''), role: 'row', tabindex: '-1',
    'data-p': e.path, 'data-drop': e.type === 'dir' && canWriteIn(e.path) ? e.path : null, 'aria-selected': String(on), draggable: wide() ? 'true' : null },
  h('span', { class: 'cb', role: 'checkbox', 'aria-checked': String(on), 'aria-label': t('files.select_item', { name: e.name }) }, icon('check')),
  h('span', { class: 'ic' }, lead(e)),
  h('span', { class: 'nm' }, h('span', { class: 't', text: e.name, title: e.name }), h('span', { class: 's', text: sub(e) })),
  h('span', { class: 'kd', text: st.search && !flat() ? parent(e.path) : k.label }),
  h('span', { class: 'sz', text: e.type === 'file' ? fmtBytes(e.size) : '–' }),
  h('span', { class: 'dt', text: fmtDate(e.mtime) }),
  h('button', { class: 'more btn ghost icon sm', type: 'button', 'aria-label': t('files.more_for', { name: e.name }) }, icon('dots')));
}

function head() {
  const col = (id, label) => h('button', { type: 'button', class: 'col c-' + id + (st.sort === id ? ' on' : ''), 'aria-sort': st.sort === id ? (st.desc ? 'descending' : 'ascending') : null,
    onclick: () => setSort(id, st.sort === id ? !st.desc : id === 'date' || id === 'size') }, h('span', { text: label }), st.sort === id ? fi('up', 'i ar' + (st.desc ? ' dn' : '')) : null);
  const all = shown().length && shown().every((e) => st.sel.has(e.path));
  return h('div', { class: 'fm-lh', role: 'row' },
    h('span', { class: 'cb', role: 'checkbox', 'aria-checked': String(!!all), 'aria-label': t('files.select_all'), tabindex: '0', onclick: () => (all ? selectNone() : selectAll()) }, icon('check')),
    h('span'), col('name', t('files.col.name')), st.search ? h('span', { class: 'col c-kind', text: t('files.col.folder') }) : col('kind', t('files.col.kind')),
    col('size', t('files.col.size')), col('date', t('files.col.date')), h('span'));
}

function paintList(quiet) {
  const scroll = ui.body.scrollTop;
  ui.viewSeg.set(grid() ? 'grid' : st.view); // a gallery is always a grid
  const list = shown();
  let content;
  if (st.search && st.search.busy) {
    skeleton();
    ui.body.prepend(searchHead());
    return paintSel();
  }
  if (!list.length) {
    content = st.search && !flat() ? empty('search', t('files.search.none'), t('files.search.none.text', { q: st.search.q }))
      : empty('folder', t('files.empty'), dirWritable() ? (wide() ? t('files.empty.drop') : t('files.empty.text')) : null);
    content.classList.add('fm-empty');
  } else {
    content = h('div', { class: 'fm-list ' + (grid() ? 'grid' : 'rows'), role: 'grid', 'aria-multiselectable': 'true', 'aria-label': st.path },
      grid() ? null : head(), list.map(rowEl));
  }
  clear(ui.body, st.search ? searchHead() : null, content,
    st.data && st.data.truncated && !st.search ? h('p', { class: 'fm-more', text: t('files.truncated') }) : null,
    st.search && st.search.truncated ? h('p', { class: 'fm-more', text: t('files.search.truncated') }) : null);
  if (quiet) ui.body.scrollTop = scroll;
  paintSel();
}

// Selection changes only flip classes, so big folders stay fast.
function paintSel() {
  if (!ui.body) return;
  for (const r of ui.body.querySelectorAll('.fm-r[data-p]')) {
    const on = st.sel.has(r.dataset.p);
    r.setAttribute('aria-selected', String(on));
    r.querySelector('.cb').setAttribute('aria-checked', String(on));
    r.classList.toggle('focus', r.dataset.p === st.focus);
    r.classList.toggle('cur', r.dataset.p === st.open);
  }
  const all = ui.body.querySelector('.fm-lh .cb');
  const list = shown();
  if (all) all.setAttribute('aria-checked', String(!!list.length && list.every((e) => st.sel.has(e.path))));
  const sel = selected(), n = sel.length, w = dirWritable() || (st.search && sel.every((e) => canChange(e.path)));
  const files = sel.filter((e) => e.type === 'file');
  const can = { copy: n > 0, cut: n > 0 && w, paste: !!st.clip && dirWritable() && !st.search, copyto: n > 0, moveto: n > 0 && w, rename: n === 1 && w,
    download: n > 0 && files.length === n, delete: n > 0 && w, upload: dirWritable() && !!st.data, mkdir: dirWritable() && !!st.data };
  for (const [k, v] of Object.entries(can)) { if (ui.tb[k]) ui.tb[k].disabled = !v; if (ui.sb[k]) ui.sb[k].disabled = !v; }
  ui.tb.paste.querySelector('.n').textContent = st.clip ? String(st.clip.paths.length) : '';
  ui.tb.paste.hidden = !st.clip; // desktop toolbar: Paste shows with a clipboard, the selection's actions with a selection
  ui.selGrp.hidden = !n;
  ui.tbN.textContent = t('files.n_selected', { n });
  for (const x of [ui.root, ui.out]) { x.classList.toggle('fm-selecting', st.selecting); x.classList.toggle('fm-ro', !dirWritable()); }
  ui.selN.textContent = t('files.n_selected', { n });
  // status line
  const ents = st.data ? st.data.entries : [];
  const dirs = ents.filter((e) => e.type === 'dir').length;
  clear(ui.foot,
    h('span', { text: st.search ? t('files.search.count', { n: list.length }) : count(ents) }),
    n ? h('span', { class: 'on', text: t('files.n_selected', { n }) + (files.length ? ' · ' + fmtBytes(files.reduce((s, e) => s + e.size, 0)) : '') }) : null,
    st.clip ? h('span', { class: 'clip' }, fi(st.clip.mode === 'cut' ? 'cut' : 'copy'), t(st.clip.mode === 'cut' ? 'files.clip.cut' : 'files.clip.copy', { n: st.clip.paths.length }),
      h('button', { type: 'button', class: 'btn ghost icon sm', 'aria-label': t('files.clip.clear'), title: t('files.clip.clear'), onclick: () => { st.clip = null; paintList(true); } }, icon('x'))) : null);
  paintPreview();
}

// --- selection --------------------------------------------------------------------------------------------------------

// Ticking shows the selection in the details panel again (st.open is the file a plain click opened there).
function picked() { st.open = ''; st.panel = true; paintSel(); }
function selectOnly(p) { st.sel = new Set(p ? [p] : []); st.focus = st.anchor = p || ''; picked(); }
function toggle(p) { if (st.sel.has(p)) st.sel.delete(p); else st.sel.add(p); st.focus = st.anchor = p; if (!wide() && !st.sel.size) st.selecting = false; picked(); }
function range(p) {
  const list = shown().map((e) => e.path);
  const a = list.indexOf(st.anchor || p), b = list.indexOf(p);
  if (a < 0 || b < 0) return selectOnly(p);
  st.sel = new Set(list.slice(Math.min(a, b), Math.max(a, b) + 1));
  st.focus = p;
  picked();
}
function selectAll() { st.sel = new Set(shown().map((e) => e.path)); picked(); }
function selectNone() { st.sel.clear(); st.selecting = false; paintSel(); }
function closePanel() { st.open = ''; st.panel = false; paintSel(); }

// Columns of the grid: tiles on the first line.
function cols() {
  const tiles = [...ui.body.querySelectorAll('.fm-r[data-p]')];
  return grid() && tiles.length ? Math.max(1, tiles.filter((r) => r.offsetTop === tiles[0].offsetTop).length) : 1;
}

function moveFocus(d, extend) {
  const list = shown();
  if (!list.length) return;
  const cur = list.findIndex((e) => e.path === st.focus);
  const e = list[cur < 0 ? 0 : Math.max(0, Math.min(list.length - 1, cur + d))], p = e.path;
  if (extend) range(p);
  else { st.focus = st.anchor = p; if (st.open) st.open = e.type === 'file' ? p : ''; paintSel(); } // an open details panel follows the arrows
  ui.body.querySelector(`.fm-r[data-p="${CSS.escape(p)}"]`)?.scrollIntoView({ block: 'nearest' });
}

// --- actions ----------------------------------------------------------------------------------------------------------

// A click or tap opens: a folder, or a file (desktop: in the details panel; @full, a double click or Enter: the full
// preview; phones: always the full preview). A search result opens in its folder.
function openEntry(e, full) {
  if (e.type === 'dir') { if (st.search) clearSearch(); nav(e.path); return; }
  if (!wide()) return filePreview(e);
  if (!full) { st.sel.clear(); st.open = st.focus = st.anchor = e.path; st.panel = true; return paintSel(); } // one open file or ticks, never both: keys and the panel always mean the same thing
  if (st.search && !flat()) { st.pending = e.path; clearSearch(); if (parent(e.path) === st.path) load(st.path, true); else nav(parent(e.path)); return; }
  filePreview(e);
}

const isText = (e) => e.type === 'file' && kindOf(e).preview === 'text';

function filePreview(e) {
  const w = canChange(e.path);
  fullPreview(e, [
    { ic: 'download', label: t('common.download'), run: () => download([e.path]), cls: 'primary' },
    isText(e) ? { ic: 'text', label: t('files.act.edit'), run: () => editText(e), disabled: !w } : null,
    isZip(e) ? { ic: 'unarchive', label: t('files.act.unzip'), run: () => unpack(e) } : null,
    { ic: 'movefolder', label: t('files.act.move'), run: () => moveTo([e.path]), disabled: !w },
    { ic: 'edit', label: t('files.act.rename'), run: () => rename(e), disabled: !w },
    { ic: 'trash', label: t('common.delete'), run: () => del([e]), disabled: !w },
  ].filter(Boolean));
}

function clip(mode, list = acting()) {
  const paths = list.map((e) => e.path);
  if (!paths.length) return;
  st.clip = { mode, paths };
  toast(t(mode === 'cut' ? 'files.clip.cut.toast' : 'files.clip.copy.toast', { n: paths.length }), 'ok');
  paintList(true);
}

async function paste(dest = st.path) {
  if (!st.clip) return;
  if (!canWriteIn(dest) || st.search) return readOnly();
  const { mode } = st.clip;
  // a cut pasted where it already is: nothing to move (the server would offer "Keep both", i.e. a rename)
  const paths = mode === 'cut' ? st.clip.paths.filter((p) => parent(p) !== dest) : st.clip.paths;
  if (!paths.length) { st.clip = null; paintList(true); return toast(t('files.pick.same'), 'ok'); }
  if (await transfer(mode === 'cut' ? 'move' : 'copy', paths, dest)) { if (mode === 'cut') st.clip = null; paintSel(); }
}

async function copyTo(paths, op = 'copy') {
  const dest = await pickFolder({ op, paths, roots: st.roots, start: canWriteIn(st.path) ? st.path : (st.roots.find((r) => r.writable) || {}).path || '/data' });
  if (dest) transfer(op, paths, dest);
}
const moveTo = (paths) => copyTo(paths, 'move');

// A new zip / unpacked folder goes next to the (first) item; from a read-only place the user picks a folder.
async function saveDir(op, paths) {
  const here = parent(paths[0]);
  return canWriteIn(here) ? here : pickFolder({ op, paths, roots: st.roots, start: (st.roots.find((r) => r.writable) || {}).path || '/data' });
}
async function makeZip(list) {
  const paths = list.map((e) => e.path), one = list.length === 1 ? list[0] : null;
  const dest = await saveDir('zip', paths);
  if (dest) zip(paths, dest, (one ? (one.type === 'dir' || !ext(one.name) ? one.name : one.name.slice(0, -ext(one.name).length - 1)) : t('files.zip.default')) + '.zip');
}
async function unpack(e) {
  const dest = await saveDir('unzip', [e.path]);
  if (dest) unzip(e.path, dest);
}
const isZip = (e) => e && e.type === 'file' && ext(e.name) === 'zip';

async function rename(e) {
  if (!e) return;
  if (!canChange(e.path)) return readOnly();
  setTimeout(() => { // select the name without its extension, like desktop file managers
    const i = document.querySelector('#layer .sheet:last-child input');
    if (i && e.type === 'file' && ext(e.name)) i.setSelectionRange(0, e.name.length - ext(e.name).length - 1);
  }, 60);
  const name = await promptSheet({ title: t('files.rename.title'), text: e.name, value: e.name, ok: t('files.act.rename'), validate: nameError });
  if (name == null || name === e.name) return;
  const d = await simple('/files/rename', { path: e.path, name }, name);
  if (d) { st.pending = d.path; if (st.search) clearSearch(); load(st.path, true); }
}

async function mkdir() {
  if (!dirWritable()) return;
  const name = await promptSheet({ title: t('files.mkdir.title'), text: t('files.mkdir.text', { folder: base(st.path) }), value: t('files.mkdir.default'), ok: t('files.mkdir.ok'), validate: nameError });
  if (name == null) return;
  const d = await simple('/files/mkdir', { path: join(st.path, name) }, name);
  if (d) { st.pending = d.path; load(st.path, true); }
}

async function del(all) {
  const list = all.filter((e) => canChange(e.path)); // read-only ones are kept, and the sheet says so
  if (!list.length) return all.length ? readOnly() : undefined;
  if (await remove(list.map((e) => e.path), list, all.length - list.length)) { st.sel.clear(); st.selecting = false; paintSel(); }
}

function pickUpload(media) {
  if (!dirWritable()) return;
  (media ? ui.mediaIn : ui.fileIn).click();
}

function setSort(id, desc) {
  st.sort = id; st.desc = !!desc;
  keep('sort', id); keep('desc', desc ? '1' : '0');
  paintList(true);
}
function setView(v) { st.view = v; keep('view', v); ui.viewSeg.set(v); paintList(true); }
function setHidden(v) { st.hidden = v; keep('hidden', v ? '1' : '0'); ui.tb.hidden.classList.toggle('on', v); ui.tb.hidden.replaceChildren(icon(v ? 'eye' : 'eyeoff')); load(st.path, true); }

async function sortSheet() {
  const v = await chooseSheet({ title: t('files.sort'), value: st.sort + (st.desc ? '-' : '+'), options: [
    { value: 'name+', label: t('files.sort.name_az') }, { value: 'name-', label: t('files.sort.name_za') },
    { value: 'date-', label: t('files.sort.newest') }, { value: 'date+', label: t('files.sort.oldest') },
    { value: 'size-', label: t('files.sort.largest') }, { value: 'size+', label: t('files.sort.smallest') }, { value: 'kind+', label: t('files.sort.kind') }] });
  if (v) setSort(v.slice(0, -1), v.endsWith('-'));
}

// Actions for the selection (or one entry); the context menu, the phone's "More" sheet and row menus use this list.
function actionsFor(list, where) {
  const n = list.length, one = n === 1 ? list[0] : null, w = list.every((e) => canChange(e.path)), filesOnly = list.every((e) => e.type === 'file');
  const paths = list.map((e) => e.path);
  return [
    one ? { ic: one.type === 'dir' ? 'folder' : 'eye', label: one.type === 'dir' ? t('files.act.open') : kindOf(one).preview ? t('files.act.preview') : t('files.act.details'), kbd: 'Enter', run: () => openEntry(one, true) } : null,
    filesOnly ? { ic: 'download', label: t('common.download'), run: () => download(paths) } : null,
    one && isText(one) ? { ic: 'text', label: t('files.act.edit'), run: () => editText(one), disabled: !w } : null,
    '-',
    where === 'menu' ? { ic: 'copy', label: t('files.act.copy'), kbd: MOD + 'C', run: () => clip('copy', list) } : null,
    where === 'menu' ? { ic: 'cut', label: t('files.act.cut'), kbd: MOD + 'X', run: () => clip('cut', list), disabled: !w } : null,
    where === 'menu' && one && one.type === 'dir' && st.clip ? { ic: 'paste', label: t('files.act.paste_into'), run: () => paste(one.path), disabled: !canWriteIn(one.path) } : null,
    { ic: 'copyto', label: t('files.act.copy_to'), run: () => copyTo(paths) },
    { ic: 'movefolder', label: t('files.act.move_to'), run: () => moveTo(paths), disabled: !w },
    { ic: 'archive', label: t('files.act.zip'), run: () => makeZip(list) },
    isZip(one) ? { ic: 'unarchive', label: t('files.act.unzip'), run: () => unpack(one) } : null,
    one ? { ic: 'edit', label: t('files.act.rename'), kbd: 'F2', run: () => rename(one), disabled: !w } : null,
    one ? { ic: 'link', label: t('files.copy_path'), run: async () => toast((await copyText(one.path)) ? t('files.path_copied') : t('common.copy_failed'), 'ok') } : null,
    '-',
    { ic: 'trash', label: n > 1 ? t('files.act.delete_n', { n }) : t('common.delete'), kbd: DEL, run: () => del(list), disabled: !w, danger: true },
  ];
}

async function sheetActions(list, title) {
  const acts = actionsFor(list, 'sheet').filter((a) => a && a !== '-');
  const v = await actionSheet({ title, text: list.length === 1 ? sub(list[0]) : null,
    items: acts.map((a, i) => ({ label: a.label, icon: a.ic === 'movefolder' ? 'move' : a.ic === 'edit' ? 'brush' : a.ic === 'text' ? 'file' : a.ic === 'folder' ? 'chev' : a.ic === 'copyto' ? 'copy' : a.ic === 'archive' ? 'package' : a.ic === 'unarchive' ? 'layers' : a.ic, value: i, danger: a.danger, disabled: a.disabled })) });
  if (v != null) acts[v].run();
}

function folderMenu(x, y) {
  const w = dirWritable();
  openMenu(x, y, [
    { ic: 'upload', label: t('files.act.upload'), run: () => pickUpload(), disabled: !w },
    { ic: 'newfolder', label: t('files.act.mkdir'), run: mkdir, disabled: !w },
    { ic: 'paste', label: st.clip ? t('files.act.paste_n', { n: st.clip.paths.length }) : t('files.act.paste'), kbd: MOD + 'V', run: () => paste(), disabled: !st.clip || !w },
    '-',
    { ic: 'selectall', label: t('files.select_all'), kbd: MOD + 'A', run: selectAll },
    { ic: 'refresh', label: t('common.refresh'), run: refresh },
    { ic: 'link', label: t('files.copy_path'), run: async () => toast((await copyText(st.path)) ? t('files.path_copied') : t('common.copy_failed'), 'ok') },
  ]);
}

// --- search -----------------------------------------------------------------------------------------------------------

const filters = { type: 'any', ext: '', min: '', max: '' };
const activeFilters = () => filters.type !== 'any' || filters.ext || filters.min || filters.max;

// @ext: a gallery (places.js): every file with one of these extensions under the folder, newest first; the filters do not apply.
async function runSearch(q, ext) {
  q = (q || '').trim();
  if (!q && !ext && !activeFilters()) return clearSearch();
  const mine = ++st.seq, f = ext ? { type: 'file', ext } : filters;
  st.search = { q, busy: true, results: [], in: st.path, flat: !!ext };
  st.sel.clear();
  paintList();
  const mb = (v) => (v ? Math.round(parseFloat(v) * 1048576) : '');
  try {
    const d = await asked(() => get('/files/search?path=' + enc(st.path) + '&q=' + enc(q) + '&type=' + f.type + (f.ext ? '&ext=' + enc(f.ext.replace(/^\./, '')) : '') +
      (f.min ? '&min_size=' + mb(f.min) : '') + (f.max ? '&max_size=' + mb(f.max) : '') + (st.hidden ? '&hidden=1' : '')));
    if (mine !== st.seq) return;
    const results = d.results || [];
    if (ext) results.sort((a, b) => b.mtime - a.mtime);
    st.search = { q, results, truncated: d.truncated, visited: d.visited, in: st.path, flat: !!ext };
    paintList();
  } catch (e) {
    if (mine !== st.seq) return;
    st.search = { q, results: [], in: st.path, flat: !!ext };
    clear(ui.body, searchHead(), h('div', { class: 'fm-state' }, errorState(e, () => runSearch(q, ext))));
  }
}

function clearSearch() {
  if (!st.search) return;
  st.search = null; ui.q.value = ''; ui.mq.value = '';
  st.sel.clear();
  ui.root.classList.remove('fm-msearch');
  paintList();
}

function searchHead() {
  const s = st.search, pl = s.flat && galleryAt(s.in);
  if (pl) return h('div', { class: 'fm-sres' }, fi(pl.icon),
    h('span', { class: 'tx' }, word(pl.label) + (s.busy ? '' : ' · ' + count(s.results))),
    h('button', { class: 'btn ghost sm', type: 'button', onclick: clearSearch }, fi('folder'), t('files.f.folders')));
  return h('div', { class: 'fm-sres' }, fi('search'),
    h('span', { class: 'tx' }, s.busy ? t('files.search.busy', { q: s.q || '…' }) : t('files.search.head', { n: fmtNum(s.results.length), q: s.q || '*', folder: s.in })),
    activeFilters() ? h('span', { class: 'pill', text: t('files.search.filtered') }) : null,
    h('button', { class: 'btn ghost sm', type: 'button', onclick: clearSearch }, icon('x'), t('files.search.clear')));
}

async function filterSheet() {
  const type = segmented({ items: [{ id: 'any', label: t('files.f.any') }, { id: 'file', label: t('files.f.files') }, { id: 'dir', label: t('files.f.folders') }], value: filters.type, label: t('files.f.type') });
  const field = (label, v, ph, mode) => { const i = h('input', { class: 'field', value: v, placeholder: ph, inputmode: mode || null, autocomplete: 'off', spellcheck: 'false' }); return [i, h('label', { class: 'fm-fl' }, h('span', { text: label }), i)]; };
  const [extIn, extRow] = field(t('files.f.ext'), filters.ext, 'pkg, elf, png');
  const [minIn, minRow] = field(t('files.f.min'), filters.min, '0', 'decimal');
  const [maxIn, maxRow] = field(t('files.f.max'), filters.max, '∞', 'decimal');
  const ok = await openSheet({ title: t('files.f.title'), text: t('files.f.text', { folder: st.path }), dismiss: false,
    body: h('div', { class: 'fm-filters' }, type, extRow, h('div', { class: 'fm-f2' }, minRow, maxRow)),
    actions: [{ label: t('files.f.apply'), cls: 'primary', value: true }, { label: t('files.f.reset'), cls: 'outline', value: 'reset' }] });
  if (ok === 'reset') Object.assign(filters, { type: 'any', ext: '', min: '', max: '' });
  else if (ok) Object.assign(filters, { type: type.querySelector('[aria-selected=true]').dataset.s, ext: extIn.value.trim(), min: minIn.value.trim(), max: maxIn.value.trim() });
  else return;
  ui.tb.filter.classList.toggle('on', !!activeFilters());
  runSearch(wide() ? ui.q.value : ui.mq.value);
}

// --- details panel (desktop): the open file, or the selection; hidden when there is neither -----------------------------

let pvKey = '';
function paintPreview() {
  if (!ui.prev) return;
  const open = st.open && byPath(st.open);
  const sel = open ? [open] : selected();
  const show = wide() && st.panel && sel.length > 0 && (!!open || roomy.matches); // floating: an opened file only, ticking rows must not cover the list
  ui.root.classList.toggle('fm-haspv', show);
  ui.prev.hidden = !show;
  const key = show ? sel.map((e) => e.path + e.mtime + e.size).join('|') : '';
  if (key === pvKey) return;
  pvKey = key;
  if (!show) return clear(ui.prev);
  const close = h('button', { class: 'btn ghost icon sm x', type: 'button', 'aria-label': t('files.pv.hide'), title: t('files.pv.hide') + ' (Esc)', onclick: closePanel }, icon('x'));
  if (sel.length === 1) {
    const e = sel[0], k = kindOf(e), w = canChange(e.path);
    const extra = h('div');
    const btn = (ic, label, run, dis, cls) => h('button', { class: 'btn ' + (cls || 'tonal') + ' sm', type: 'button', disabled: dis || null, onclick: run, title: label, 'aria-label': label }, fi(ic), cls ? h('span', { text: label }) : null);
    clear(ui.prev, close,
      h('div', { class: 'fm-pv-media k-' + k.k }, media(e)),
      h('p', { class: 'fm-pv-name', text: e.name }),
      h('p', { class: 'fm-pv-sub', text: [k.label, e.type === 'file' ? fmtBytes(e.size) : ''].filter(Boolean).join(' · ') }),
      h('div', { class: 'fm-pv-acts' },
        e.type === 'dir' ? btn('folder', t('files.act.open'), () => openEntry(e), false, 'primary') : btn('download', t('common.download'), () => download([e.path]), false, 'primary'),
        e.type === 'file' && k.preview ? h('a', { class: 'btn tonal sm', href: fileUrl(e.path, true), target: '_blank', rel: 'noopener', title: t('files.pv.open'), 'aria-label': t('files.pv.open') }, icon('share')) : null,
        isText(e) ? btn('text', t('files.act.edit'), () => editText(e), !w, 'outline') : null,
        btn('edit', t('files.act.rename'), () => rename(e), !w), btn('movefolder', t('files.act.move_to'), () => moveTo([e.path]), !w), btn('trash', t('common.delete'), () => del([e]), !w)),
      extra);
    const paintDetails = (s) => clear(extra, details(e, s));
    paintDetails(st.stats.get(e.path));
    if (e.type === 'dir' && !st.stats.has(e.path)) asked(() => get('/files/stat?path=' + enc(e.path) + (st.hidden ? '&hidden=1' : ''))).then((s) => { st.stats.set(e.path, s); if (pvKey === key) paintDetails(s); }).catch(() => {});
    return;
  }
  const files = sel.filter((e) => e.type === 'file');
  clear(ui.prev, close, h('div', { class: 'fm-pv-media stack' }, sel.slice(0, 3).map((e) => h('span', { class: 'card' }, fi(kindOf(e).ic)))),
    h('p', { class: 'fm-pv-name', text: t('files.n_selected', { n: sel.length }) }),
    h('p', { class: 'fm-pv-sub', text: [count(sel), files.length ? fmtBytes(files.reduce((s, e) => s + e.size, 0)) : ''].filter(Boolean).join(' · ') }),
    h('ul', { class: 'fm-pv-names' }, sel.slice(0, 12).map((e) => h('li', null, fi(kindOf(e).ic), h('span', { class: 'ell', text: e.name }))),
      sel.length > 12 ? h('li', { class: 'muted', text: t('files.delete.more', { n: sel.length - 12 }) }) : null));
}

// --- input: pointer, keyboard, drag and drop --------------------------------------------------------------------------

function rowOf(ev) { const r = ev.target.closest('.fm-r[data-p]'); return r && ui.body.contains(r) ? r : null; }

let press = null, suppress = false;
function bindList() {
  const body = ui.body;
  body.addEventListener('click', (ev) => {
    if (suppress) { suppress = false; return; }
    const r = rowOf(ev);
    if (!r) { if (wide() && !ev.target.closest('.fm-lh,button,a,input')) { st.open = st.focus = ''; selectNone(); } return; }
    const p = r.dataset.p, e = byPath(p);
    if (!e) return;
    if (ev.target.closest('.more')) return sheetActions([e], e.name);
    if (ev.target.closest('.cb')) { if (!wide()) st.selecting = true; return toggle(p); }
    if (!wide()) { if (st.selecting) toggle(p); else openEntry(e); return; }
    if (ev.shiftKey) range(p);
    else if (ev.metaKey || ev.ctrlKey) toggle(p);
    else openEntry(e);
  });
  body.addEventListener('dblclick', (ev) => { const r = rowOf(ev); if (r && wide() && !ev.target.closest('.cb')) { const e = byPath(r.dataset.p); if (e && e.type === 'file') openEntry(e, true); } });
  body.addEventListener('contextmenu', (ev) => {
    if (!wide()) { ev.preventDefault(); return; }
    ev.preventDefault();
    const r = rowOf(ev);
    if (!r) return folderMenu(ev.clientX, ev.clientY);
    // a ticked row: the menu is for the whole selection; any other row: for that row alone, nothing gets ticked
    const e = byPath(r.dataset.p);
    if (!e) return;
    if (!st.sel.has(e.path)) { st.focus = st.anchor = e.path; paintSel(); }
    openMenu(ev.clientX, ev.clientY, actionsFor(st.sel.has(e.path) ? selected() : [e], 'menu'));
  });
  // phones: long press enters selection mode
  body.addEventListener('pointerdown', (ev) => {
    if (wide() || ev.pointerType === 'mouse') return;
    const r = rowOf(ev);
    if (!r || ev.target.closest('.more')) return;
    press = { x: ev.clientX, y: ev.clientY, timer: setTimeout(() => {
      press = null; suppress = true;
      if (navigator.vibrate) navigator.vibrate(12);
      st.selecting = true;
      if (!st.sel.has(r.dataset.p)) toggle(r.dataset.p); else paintSel();
    }, 450) };
  });
  const cancelPress = (ev) => { if (press && (ev.type !== 'pointermove' || Math.hypot(ev.clientX - press.x, ev.clientY - press.y) > 8)) { clearTimeout(press.timer); press = null; } };
  for (const t2 of ['pointermove', 'pointerup', 'pointercancel']) body.addEventListener(t2, cancelPress);

  // drag: rows onto folders / crumbs / drives move (copy with Alt or Ctrl); files from the desktop upload
  ui.root.addEventListener('dragstart', (ev) => {
    const r = rowOf(ev);
    if (!r) return;
    const paths = st.sel.has(r.dataset.p) ? selected().map((e) => e.path) : [r.dataset.p]; // an unticked row drags alone
    ev.dataTransfer.setData('application/x-ak-files', JSON.stringify(paths));
    ev.dataTransfer.setData('text/plain', paths.join('\n'));
    ev.dataTransfer.effectAllowed = 'copyMove';
    const ghost = h('div', { class: 'fm-ghost' }, fi(paths.length > 1 ? 'copy' : kindOf(byPath(paths[0])).ic), paths.length > 1 ? t('files.n_items', { n: paths.length }) : base(paths[0]));
    document.body.append(ghost);
    ev.dataTransfer.setDragImage(ghost, 16, 16);
    setTimeout(() => ghost.remove(), 0);
  });
  let over = null;
  const setOver = (el) => { if (over === el) return; if (over) over.classList.remove('dropon'); over = el; if (el) el.classList.add('dropon'); };
  const targetOf = (ev) => {
    const internal = ev.dataTransfer.types.includes('application/x-ak-files'), files = ev.dataTransfer.types.includes('Files');
    if (!internal && !files) return null;
    const el = ev.target.closest && ev.target.closest('[data-drop]');
    if (el && ui.root.contains(el)) return el;
    if (!ui.root.contains(ev.target)) return null;
    if (ev.target.closest('.fm-main') && dirWritable() && !st.search && files) return ui.main;
    return null;
  };
  // PC files dropped anywhere on the page while Files is open never reach the browser (it would open or download
  // them and leave the remote, dropping the uploads in the tray)
  const pcFiles = (ev) => ui.root.classList.contains('on') && ev.dataTransfer && ev.dataTransfer.types.includes('Files');
  document.addEventListener('dragover', (ev) => {
    if (!ui.root.classList.contains('on')) return;
    const el = targetOf(ev);
    setOver(el);
    if (!el && !pcFiles(ev)) return;
    ev.preventDefault();
    ev.dataTransfer.dropEffect = !el ? 'none' : ev.dataTransfer.types.includes('Files') ? 'copy' : ev.altKey || ev.ctrlKey || ev.metaKey ? 'copy' : 'move';
  });
  ui.root.addEventListener('dragleave', (ev) => { if (!ui.root.contains(ev.relatedTarget)) setOver(null); });
  document.addEventListener('drop', (ev) => {
    if (!ui.root.classList.contains('on')) return;
    const el = targetOf(ev);
    setOver(null);
    if (!el) {
      if (pcFiles(ev)) { ev.preventDefault(); toast(t('files.pick.read_only'), 'err'); }
      return;
    }
    ev.preventDefault();
    const dest = el === ui.main ? st.path : el.dataset.drop;
    const raw = ev.dataTransfer.getData('application/x-ak-files');
    if (raw) {
      const paths = JSON.parse(raw).filter((p) => p !== dest && parent(p) !== dest);
      if (paths.length) transfer(ev.altKey || ev.ctrlKey || ev.metaKey ? 'copy' : 'move', paths, dest);
    } else if (ev.dataTransfer.files.length) uploadFiles(ev.dataTransfer.files, dest);
  });
  ui.root.addEventListener('dragend', () => setOver(null));
}

function onKey(ev) {
  if (!ui.root.classList.contains('on') || !wide()) return;
  if (document.querySelector('#layer .sheet, .fm-menu, .fm-full')) return;
  const tag = ev.target.tagName;
  if (tag === 'INPUT' || tag === 'TEXTAREA' || ev.target.isContentEditable) {
    if (ev.key === 'Escape' && ev.target === ui.q) { ui.q.blur(); clearSearch(); }
    return;
  }
  if (tag === 'VIDEO' || tag === 'AUDIO') return;
  const mod = ev.metaKey || ev.ctrlKey, k = ev.key;
  const sel = acting();
  const run = (fn) => { ev.preventDefault(); fn(); };
  if (mod && k.toLowerCase() === 'a') return run(selectAll);
  if (mod && k.toLowerCase() === 'c' && sel.length) return run(() => clip('copy', sel));
  if (mod && k.toLowerCase() === 'x' && sel.length) return run(() => (sel.every((e) => canChange(e.path)) ? clip('cut', sel) : readOnly()));
  if (mod && k.toLowerCase() === 'v' && st.clip) return run(() => paste());
  if ((mod && k.toLowerCase() === 'f') || (k === '/' && !mod)) return run(() => ui.q.focus());
  if (ev.metaKey && k === 'Backspace' && sel.length) return run(() => del(sel)); // Mac: ⌘⌫ deletes
  if (ev.metaKey && k === 'ArrowUp') return run(() => (st.search ? clearSearch() : up())); // Mac: ⌘↑ goes up
  if (mod) return;
  if (k === 'ArrowDown' || k === 'ArrowUp') return run(() => moveFocus((k === 'ArrowDown' ? 1 : -1) * cols(), ev.shiftKey));
  if ((k === 'ArrowRight' || k === 'ArrowLeft') && grid()) return run(() => moveFocus((k === 'ArrowRight') !== (document.dir === 'rtl') ? 1 : -1, ev.shiftKey));
  if (k === 'Enter' && (st.focus || sel.length === 1)) { const e = byPath(st.focus) || sel[0]; if (e) return run(() => openEntry(e, true)); }
  if (k === ' ' && byPath(st.focus)) return run(() => toggle(st.focus));
  if (k === 'Backspace' || (ev.altKey && k === 'ArrowUp')) return run(() => (st.search ? clearSearch() : up()));
  if (k === 'Delete' && sel.length) return run(() => del(sel));
  if (k === 'F2' && sel.length === 1) return run(() => rename(sel[0]));
  if (k === 'Escape') return run(() => (st.sel.size ? selectNone() : st.open ? closePanel() : clearSearch()));
}

// --- layout -----------------------------------------------------------------------------------------------------------

function tbtn(id, ic, label, onclick, kbd) {
  const b = h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': label, title: kbd ? label + ' (' + kbd + ')' : label, onclick }, fi(ic));
  ui.tb[id] = b;
  return b;
}

function build(el) {
  ui.root = el;
  el.classList.add('fm-view');
  ui.tb = {};
  ui.sb = {};
  const fileIn = h('input', { type: 'file', multiple: true, hidden: true, onchange: () => { uploadFiles(fileIn.files, st.path); fileIn.value = ''; } });
  const mediaIn = h('input', { type: 'file', multiple: true, accept: 'image/*,video/*', hidden: true, onchange: () => { uploadFiles(mediaIn.files, st.path); mediaIn.value = ''; } });
  Object.assign(ui, { fileIn, mediaIn });
  ui.drives = h('div', { class: 'fm-drives' });
  ui.side = h('aside', { class: 'fm-side', 'aria-label': t('files.drives') }, ui.drives);
  mountMe(ui.side); // desktop: the signed-in account at the foot of the sidebar
  ui.chips = h('div', { class: 'chips fm-chips', role: 'tablist', 'aria-label': t('files.drives') });
  ui.usage = h('div', { class: 'fm-usage' });
  ui.placesBtn = h('button', { class: 'btn tonal', type: 'button', 'aria-haspopup': 'dialog', hidden: true, onclick: placesSheet }, icon('compass'), h('span', { text: t('files.places') }));
  ui.crumbs = h('div', { class: 'fm-crumbs' });
  // desktop: a short field that grows while it is used; the long hint only fits the grown field
  ui.q = h('input', { class: 'field', type: 'search', placeholder: t('files.search'), 'aria-label': t('files.search.ph'), title: t('files.search') + ' (/)', enterkeyhint: 'search',
    onfocus: () => { ui.q.placeholder = t('files.search.ph'); }, onblur: () => { ui.q.placeholder = t('files.search'); },
    onkeydown: (e) => { if (e.key === 'Enter') runSearch(ui.q.value); }, oninput: debounce(() => { if (ui.q.value.trim().length >= 2) runSearch(ui.q.value); else if (!ui.q.value && st.search) clearSearch(); }, 450) });
  ui.mq = h('input', { class: 'field', type: 'search', placeholder: t('files.search.ph'), 'aria-label': t('files.search'), enterkeyhint: 'search',
    onkeydown: (e) => { if (e.key === 'Enter') { runSearch(ui.mq.value); ui.mq.blur(); } } });
  ui.viewSeg = segmented({ label: t('files.view'), value: st.view, items: [{ id: 'list', label: t('files.view.list') }, { id: 'grid', label: t('files.view.grid') }], onChange: setView });
  ui.viewSeg.classList.add('fm-vseg');
  for (const b of ui.viewSeg.children) { b.prepend(fi(b.dataset.s === 'grid' ? 'gridv' : 'list')); b.title = b.textContent; b.setAttribute('aria-label', b.textContent); b.lastChild.classList.add('sr'); }
  const sortBtn = h('button', { class: 'btn ghost sm fm-sortb', type: 'button', onclick: (e) => {
    const b = e.currentTarget.getBoundingClientRect();
    const opt = (id, desc, label) => ({ ic: st.sort === id && st.desc === desc ? 'check' : 'dot', label, run: () => setSort(id, desc) });
    openMenu(b.left, b.bottom + 4, [opt('name', false, t('files.sort.name_az')), opt('name', true, t('files.sort.name_za')), opt('date', true, t('files.sort.newest')), opt('date', false, t('files.sort.oldest')),
      opt('size', true, t('files.sort.largest')), opt('size', false, t('files.sort.smallest')), opt('kind', false, t('files.sort.kind'))]);
  } }, icon('sort'), h('span', { text: t('files.sort') }));
  const sel = () => selected().map((e) => e.path);
  const tools = h('div', { class: 'fm-tools', role: 'toolbar', 'aria-label': t('files.tools') },
    h('div', { class: 'grp' },
      ui.tb.upload = h('button', { class: 'btn primary sm', type: 'button', title: t('files.act.upload'), onclick: () => pickUpload() }, icon('upload'), h('span', { text: t('files.act.upload') })),
      ui.tb.mkdir = h('button', { class: 'btn tonal sm', type: 'button', title: t('files.act.mkdir'), onclick: mkdir }, fi('newfolder'), h('span', { text: t('files.act.mkdir') })),
      tbtn('paste', 'paste', t('files.act.paste'), () => paste(), MOD + 'V')),
    // the selection's actions: only there while something is ticked
    ui.selGrp = h('div', { class: 'grp ic sel', hidden: true },
      ui.tbN = h('span', { class: 'cnt' }),
      tbtn('copy', 'copy', t('files.act.copy'), () => clip('copy'), MOD + 'C'), tbtn('cut', 'cut', t('files.act.cut'), () => clip('cut'), MOD + 'X'),
      h('span', { class: 'div' }),
      tbtn('copyto', 'copyto', t('files.act.copy_to'), () => copyTo(sel())), tbtn('moveto', 'movefolder', t('files.act.move_to'), () => moveTo(sel())),
      tbtn('rename', 'edit', t('files.act.rename'), () => rename(selected()[0]), 'F2'), tbtn('download', 'download', t('common.download'), () => download(sel())),
      tbtn('delete', 'trash', t('common.delete'), () => del(selected()), DEL),
      tbtn('unsel', 'x', t('files.sel.exit'), selectNone, 'Esc')),
    h('div', { class: 'grp end' }, sortBtn, ui.viewSeg,
      tbtn('hidden', st.hidden ? 'eye' : 'eyeoff', t('files.hidden'), () => setHidden(!st.hidden)),
      tbtn('refresh', 'refresh', t('common.refresh'), refresh)));
  ui.tb.paste.append(h('span', { class: 'n' }));
  ui.tb.hidden.classList.toggle('on', st.hidden);

  const searchBox = h('div', { class: 'fm-search' }, fi('search'), ui.q,
    ui.tb.filter = h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('files.f.title'), title: t('files.f.title'), onclick: filterSheet }, icon('sliders')));
  ui.note = h('div', { class: 'fm-note', role: 'note', hidden: true });
  ui.body = h('div', { class: 'fm-body stage' });
  ui.foot = h('div', { class: 'fm-foot', 'aria-live': 'polite' });
  ui.prev = h('aside', { class: 'fm-prev', 'aria-label': t('files.pv.title') });
  ui.main = h('section', { class: 'fm-main' },
    h('div', { class: 'fm-top' }, ui.crumbs, searchBox), tools, ui.note, ui.body, ui.foot);

  // phones: a sticky bar with the path (or the selection count) and its buttons
  ui.selN = h('span', { class: 't' });
  const bar = h('div', { class: 'fm-mbar' },
    h('div', { class: 'nrm' }, ui.crumbs.cloneNode(false), // replaced below by the shared crumbs on phones
      h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('files.search'), onclick: () => { ui.root.classList.toggle('fm-msearch'); if (ui.root.classList.contains('fm-msearch')) ui.mq.focus(); else clearSearch(); } }, icon('search')),
      h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('files.more'), onclick: phoneMore }, icon('dots'))),
    h('div', { class: 'selh' },
      h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('files.sel.exit'), onclick: selectNone }, icon('x')), ui.selN,
      h('button', { class: 'btn ghost sm', type: 'button', title: t('files.select_all'), onclick: () => (selected().length === shown().length ? (st.sel.clear(), paintSel()) : selectAll()) }, fi('selectall'), h('span', { text: t('files.select_all') }))),
    h('div', { class: 'msearch' }, fi('search'), ui.mq,
      h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('files.f.title'), onclick: filterSheet }, icon('sliders')),
      h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('common.close'), onclick: () => { ui.root.classList.remove('fm-msearch'); clearSearch(); } }, icon('x'))));
  ui.mbar = bar;

  const sbtn = (id, ic, label, run) => (ui.sb[id] = h('button', { type: 'button', onclick: run }, fi(ic), h('span', { text: label })));
  ui.selbar = h('div', { class: 'fm-selbar', role: 'toolbar', 'aria-label': t('files.tools') },
    sbtn('copyto', 'copyto', t('files.act.copy'), () => copyTo(selected().map((e) => e.path))),
    sbtn('moveto', 'movefolder', t('files.act.move'), () => moveTo(selected().map((e) => e.path))),
    sbtn('rename', 'edit', t('files.act.rename'), () => rename(selected()[0])),
    sbtn('delete', 'trash', t('common.delete'), () => del(selected())),
    sbtn('download', 'download', t('common.download'), () => download(selected().map((e) => e.path))),
    sbtn('more', 'dots', t('files.more'), () => { const s = selected(); if (s.length) sheetActions(s, t('files.n_selected', { n: s.length })); }));
  ui.fab = h('button', { class: 'fm-fab', type: 'button', 'aria-label': t('files.add'), onclick: phoneAdd }, icon('plus'));
  ui.tray = h('div', { class: 'fm-tray', role: 'status', 'aria-live': 'polite', hidden: true });

  clear(el,
    h('div', { class: 'fm-ph' }, pageHead({ title: t('tab.files'), sub: t('files.sub'), acts: ui.placesBtn }), ui.chips, ui.usage),
    bar,
    h('div', { class: 'fm' }, ui.side, ui.main, ui.prev),
    fileIn, mediaIn);
  // the pieces pinned to the screen live outside the views: a transformed or contained ancestor (the tab animation)
  // would pin position:fixed to itself instead of the screen
  ui.out = h('div', { class: 'fm-out', hidden: true }, ui.selbar, ui.fab);
  document.body.prepend(ui.out);
  mountTray(ui.tray, refresh);
  bindList();
  // one crumbs element, moved between the desktop top row and the phone bar
  // the floating details panel starts under the toolbar rows, however they wrap
  const fit = new ResizeObserver(() => { fitCrumbs(); ui.prev.style.setProperty('--fm-pvtop', ui.body.getBoundingClientRect().top - ui.prev.parentNode.getBoundingClientRect().top - ui.prev.parentNode.clientTop + 'px'); });
  fit.observe(ui.crumbs); fit.observe(ui.body);
  roomy.addEventListener('change', paintPreview);
  const place = () => { const slot = wide() ? ui.main.querySelector('.fm-top') : bar.querySelector('.nrm'); if (ui.crumbs.parentNode !== slot) slot.prepend(ui.crumbs); (wide() ? ui.side : ui.out).append(ui.tray); pvKey = ''; paintPreview(); };
  bar.querySelector('.nrm').firstChild.remove();
  matchMedia('(min-width:900px)').addEventListener('change', () => { place(); paintList(true); });
  place();
}

async function phoneMore() {
  const v = await actionSheet({ title: base(st.path) || '/', text: st.path, items: [
    { label: t('files.sel.start'), icon: 'checks', value: 'select', disabled: !shown().length },
    { label: t('files.sort'), icon: 'sort', value: 'sort', sub: t('files.sort.' + ({ name: st.desc ? 'name_za' : 'name_az', date: st.desc ? 'newest' : 'oldest', size: st.desc ? 'largest' : 'smallest', kind: 'kind' })[st.sort]) },
    { label: st.view === 'grid' ? t('files.view.list') : t('files.view.grid'), icon: st.view === 'grid' ? 'menu' : 'grid', value: 'view' },
    { label: st.hidden ? t('files.hidden.hide') : t('files.hidden.show'), icon: st.hidden ? 'eyeoff' : 'eye', value: 'hidden' },
    st.clip ? { label: t('files.act.paste_n', { n: st.clip.paths.length }), icon: 'download', value: 'paste', disabled: !dirWritable() } : null,
    { label: t('files.copy_path'), icon: 'link', value: 'path' },
    { label: t('common.refresh'), icon: 'refresh', value: 'refresh' },
  ] });
  if (v === 'select') { st.selecting = true; paintSel(); }
  else if (v === 'sort') sortSheet();
  else if (v === 'view') setView(st.view === 'grid' ? 'list' : 'grid');
  else if (v === 'hidden') setHidden(!st.hidden);
  else if (v === 'paste') paste();
  else if (v === 'path') toast((await copyText(st.path)) ? t('files.path_copied') : t('common.copy_failed'), 'ok');
  else if (v === 'refresh') refresh();
}

async function phoneAdd() {
  const v = await actionSheet({ title: t('files.add'), text: t('files.add.text', { folder: st.path }), items: [
    { label: t('files.add.files'), icon: 'file', value: 'files' },
    { label: t('files.add.media'), icon: 'image', value: 'media' },
    { label: t('files.act.mkdir'), icon: 'plusbox', value: 'mkdir' },
  ] });
  if (v === 'files' || v === 'media') pickUpload(v === 'media');
  else if (v === 'mkdir') mkdir();
}

export default {
  id: 'files', icon: 'files',
  mount(el) {
    build(el);
    ui.wall = mountWall(ui.out); // desktop: the Home wallpaper in the frame around the explorer
    loadRoots();
    document.addEventListener('keydown', onKey);
    on('changed', (d) => { if (d.domain === 'files') refetch(); });
    on('resync', () => { st.there.clear(); checkPlaces(); refetch(); });
  },
  route(rest, dir) {
    ui.out.hidden = false;
    ui.wall.show(true);
    const p = rest.length ? (rest[0] === '/' ? '/' : '/' + rest.join('/')) : dir === 'tab' && st.path ? st.path : '/data';
    if (p !== st.path || !st.data) load(p);
    else if (dir === 'tab') load(p, true);
  },
  leave() { closeMenu(); ui.out.hidden = true; ui.wall.show(false); },
};
