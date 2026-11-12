// Games & apps (#/console/apps): installed titles as an icon grid, search, filter, sort,
// a detail sheet with everything GET /apps/{id} returns, launch and close. Running state live from SSE `app`.
import { h, icon, clear, row, empty, errorState } from '../../ui/dom.js';
import { t, fmtBytes, fmtNum } from '../../i18n.js';
import { pageHead } from '../../ui/kit.js';
import { get, post, enc } from '../../api.js';
import { on } from '../../sse.js';
import { go } from '../../router.js';
import { toast, toastErr } from '../../ui/toast.js';
import { openSheet, confirmSheet, chooseSheet } from '../../ui/sheet.js';
import { withApproval } from '../../ui/approve.js';
import { platformGlyph, prependPlatform } from '../../ui/platform.js';

const CAT = { game: [t('apps.cat.game'), 'pad'], app: [t('apps.cat.app'), 'appwindow'], homebrew: [t('apps.cat.homebrew'), 'package'] };
const LOC = { internal: t('apps.loc.internal'), external: t('apps.loc.external'), dump: t('apps.loc.dump') };
const FILTERS = [['all', t('common.all')], ['game', t('console.games')], ['app', t('apps.filter.apps')], ['homebrew', t('apps.cat.homebrew')], ['hidden', t('apps.hidden')]];
const SORTS = [
  { value: 'name', label: t('apps.sort.name'), sub: t('apps.sort.name.sub') },
  { value: 'tid', label: t('apps.title_id') },
  { value: 'size', label: t('apps.sort.size'), sub: t('apps.sort.size.sub') },
  { value: 'platform', label: t('apps.sort.platform'), sub: t('apps.sort.platform.sub') },
];

let el = null, grid, chips, head, runBox, sortBtn, search;
let items = null, running = null, filter = 'all', sort = 'name', query = '', loading = false;
const tiles = new Map(); // title_id -> tile

const catOf = (a) => CAT[a.category] || CAT.app;
const plat = (a) => (a.platform ? platformGlyph(a.platform) : null);
const errMsg = { other_running: t('errors.other_running'), not_running: t('apps.err.not_running'), not_found: t('apps.err.not_found') };
const fail = (e) => { if (errMsg[e.code]) e.message = errMsg[e.code]; toastErr(e); };

// Icon with a fixed square, a shimmer until it loads and the category glyph when there is none.
function art(a, cls = 'art') {
  const box = h('span', { class: cls + ' sk' });
  const fallback = () => { box.classList.remove('sk'); box.classList.add('none'); clear(box, icon(catOf(a)[1])); };
  if (!a.icon) { fallback(); return box; }
  const img = h('img', { src: a.icon, alt: '', loading: 'lazy', decoding: 'async' });
  img.addEventListener('load', () => { box.classList.remove('sk'); img.classList.add('on'); }, { once: true });
  img.addEventListener('error', fallback, { once: true });
  box.append(img);
  return box;
}

function tile(a) {
  const el = h('button', { class: 'app' + (a.running ? ' run' : ''), type: 'button', 'aria-label': a.running ? t('apps.aria.running', { name: a.title }) : a.title, onclick: () => detail(a) },
    h('span', { class: 'frame' }, art(a), a.hidden ? h('span', { class: 'hid', title: t('apps.hidden') }, icon('eyeoff')) : null,
      h('span', { class: 'pill ok runpill' }, h('span', { class: 'dot on' }), t('common.running'))),
    h('span', { class: 'nm', text: a.title || a.title_id }),
    h('span', { class: 'id mono', text: a.title_id }),
    h('span', { class: 'meta' }, plat(a), ' ' + [a.version, catOf(a)[0]].filter(Boolean).join(' · ')));
  tiles.set(a.title_id, el);
  return el;
}

function visible() {
  const q = query.trim().toLowerCase();
  const list = (items || []).filter((a) => (filter === 'hidden' ? a.hidden : !a.hidden && (filter === 'all' || a.category === filter))
    && (!q || [a.title, a.title_id, a.content_id].some((v) => v && v.toLowerCase().includes(q))));
  const by = {
    name: (x, y) => x.title.localeCompare(y.title, undefined, { sensitivity: 'base' }),
    tid: (x, y) => x.title_id.localeCompare(y.title_id),
    size: (x, y) => (y.size || 0) - (x.size || 0),
    platform: (x, y) => y.platform.localeCompare(x.platform) || x.title.localeCompare(y.title),
  }[sort];
  return list.sort(by);
}

function paintChips() {
  const n = (id) => (items || []).filter((a) => (id === 'hidden' ? a.hidden : !a.hidden && (id === 'all' || a.category === id))).length;
  chips.replaceChildren(...FILTERS.map(([id, label]) => h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(id === filter),
    onclick: () => { filter = id; paintChips(); paintGrid(); } }, label, h('span', { class: 'cn mono', text: String(n(id)) }))));
}

function paintGrid() {
  tiles.clear();
  const list = visible();
  if (!list.length) {
    clear(grid, empty(query ? 'search' : 'pad', query ? t('common.no_matches') : t('common.nothing_here'), query ? t('apps.empty.query', { q: query }) : filter === 'hidden' ? t('apps.empty.hidden') : t('apps.empty.kind')));
    grid.classList.add('none');
    return;
  }
  grid.classList.remove('none');
  clear(grid, list.map(tile));
}

// The running title on top, with Close.
function paintRunning() {
  const a = running && (items || []).find((x) => x.title_id === running.title_id);
  if (!a) { runBox.hidden = true; runBox.replaceChildren(); return; }
  runBox.hidden = false;
  const r = row({
    lead: art(a, 'art mini'), t: a.title, s: [a.title_id, a.version].filter(Boolean).join(' · '), cls: 'tap runrow', tap: () => detail(a),
    end: h('button', { class: 'btn outline sm', type: 'button', onclick: () => closeApp(a) }, icon('xcircle'), h('span', { class: 'lbl', text: t('common.close') })),
  });
  prependPlatform(r.querySelector('.s'), a.platform);
  clear(runBox, h('div', { class: 'list' }, r));
}

function setRunning(r) {
  running = r && r.title_id ? r : null;
  for (const a of items || []) a.running = !!running && a.title_id === running.title_id;
  for (const [id, tl] of tiles) {
    const on = !!running && id === running.title_id;
    tl.classList.toggle('run', on);
    tl.setAttribute('aria-label', on ? t('apps.aria.running', { name: tl.querySelector('.nm').textContent }) : tl.querySelector('.nm').textContent);
  }
  paintRunning();
  for (const fn of watchers) fn();
}
const watchers = new Set(); // open detail sheets

function paintAll() {
  head.querySelector('.lead').textContent = items ? t('apps.count', { n: items.length }) : '';
  paintChips();
  paintRunning();
  paintGrid();
}

async function load(refresh) {
  if (loading) return;
  loading = true;
  if (!items) clear(grid, Array.from({ length: 12 }, () => h('span', { class: 'app skel' }, h('span', { class: 'frame' }, h('span', { class: 'art sk' })), h('span', { class: 'sk ln' }), h('span', { class: 'sk ln2' }))));
  try {
    const d = await get('/apps' + (refresh ? '?refresh=1' : ''));
    items = d.items || [];
    running = d.running || null;
    paintAll();
    if (refresh) toast(t('common.list_refreshed'), 'ok');
  } catch (e) {
    if (!items) clear(grid, errorState(e, () => load()));
    else toastErr(e);
  } finally { loading = false; }
}

// --- launch / close ---------------------------------------------------------

async function launchApp(a, status) {
  const say = (text) => status && status(text, 'busy');
  say(t('apps.starting'));
  try {
    const r = await withApproval(() => post(`/apps/${enc(a.title_id)}/launch`), t('approve.reason.start_game'));
    if (r && r.already_running) { status && status(t('apps.already'), 'ok'); toast(t('apps.already.toast', { name: a.title }), 'ok'); setRunning(r); return; }
    if (running && running.title_id === a.title_id) { status && status(t('apps.running_ps5'), 'ok'); return; } // SSE `app` was first
    say(t('apps.opening'));
    setTimeout(() => { if (!running || running.title_id !== a.title_id) load(); }, 6000); // in case the event is missed
  } catch (e) {
    if (e.code === 'other_running' && running) {
      const other = (items || []).find((x) => x.title_id === running.title_id);
      status && status('', '');
      const ok = await confirmSheet({ title: t('apps.close.title', { name: other ? other.title : running.title_id }), danger: true, ok: t('apps.close_start'),
        text: t('apps.close_start.text', { name: a.title }) });
      if (!ok) return;
      if (await closeApp(other || running, status, true)) return launchApp(a, status);
      return;
    }
    status && status(errMsg[e.code] || e.message, 'err');
    fail(e);
  }
}

async function closeApp(a, status, confirmed) {
  if (!confirmed && !(await confirmSheet({ title: t('apps.close.title', { name: a.title || a.title_id }), danger: true, ok: t('common.close'), text: t('apps.close.text') }))) return false;
  status && status(t('apps.closing'), 'busy');
  try {
    await withApproval(() => post(`/apps/${enc(a.title_id)}/close`));
    setRunning(null);
    status && status(t('apps.closed'), 'ok');
    toast(t('apps.closed.toast', { name: a.title || a.title_id }), 'ok');
    return true;
  } catch (e) {
    status && status(errMsg[e.code] || e.message, 'err');
    fail(e);
    return false;
  }
}

// --- detail sheet -----------------------------------------------------------

const LABELS = { title_id: t('apps.title_id'), title: t('apps.sort.name'), content_id: 'Content ID', version: t('apps.f.version'), platform: t('apps.sort.platform'), category: t('apps.f.type'),
  location: t('apps.f.location'), size: t('apps.sort.size'), hidden: t('apps.hidden'), running: t('common.running'), mount_path: t('apps.f.mount'), patch: t('apps.f.patch') };
const SKIP = new Set(['icon', 'param']);

function show(k, v) {
  if (v == null || v === '') return '–';
  if (k === 'size') return t('apps.size', { size: fmtBytes(v), bytes: fmtNum(Number(v)) });
  if (k === 'platform') return String(v).toUpperCase();
  if (k === 'category') return (CAT[v] || [v])[0];
  if (k === 'location') return LOC[v] || v;
  if (k === 'patch') return v.size != null ? t('common.installed') + ' · ' + fmtBytes(v.size) : t('common.installed');
  if (typeof v === 'boolean') return v ? t('common.yes') : t('common.no');
  if (typeof v === 'object') return JSON.stringify(v);
  return String(v);
}

// param.json / SFO: nested objects flattened to dotted keys.
function flat(o, pre = '', out = []) {
  for (const [k, v] of Object.entries(o || {})) {
    if (v && typeof v === 'object' && !Array.isArray(v)) flat(v, pre + k + '.', out);
    else out.push([pre + k, Array.isArray(v) ? JSON.stringify(v) : String(v)]);
  }
  return out;
}

// Behind the sheet's top: the game's own background (pic1, else pic0) fading down into the sheet, else its icon blurred.
function sheetArt(a) {
  const img = (cls, src) => {
    const i = h('img', { class: cls, src, alt: '', decoding: 'async' });
    i.addEventListener('load', () => i.classList.add('on'), { once: true });
    i.addEventListener('error', () => i.remove(), { once: true });
    return i;
  };
  return h('div', { class: 'appbg', 'aria-hidden': 'true' }, a.icon ? img('ic', a.icon) : null, img('pic', `/api/v1/apps/${enc(a.title_id)}/background`));
}

const kvRow = (t, v) => row({ t, cls: v.length > 28 ? 'stack' : '', end: h('span', { class: 'v', text: v }) });

function detail(a0) {
  let a = a0;
  const status = h('p', { class: 'stat-line', 'aria-live': 'polite' });
  const prog = h('div', { class: 'prog ind', hidden: true }, h('i'));
  const setStatus = (text, kind) => {
    status.textContent = text;
    status.className = 'stat-line' + (kind ? ' ' + kind : '');
    prog.hidden = kind !== 'busy';
    for (const b of acts.querySelectorAll('button')) b.disabled = kind === 'busy';
  };
  const acts = h('div', { class: 'acts' });
  const paintActs = () => {
    const on = !!running && running.title_id === a.title_id;
    pills.replaceChildren(...[on ? h('span', { class: 'pill ok' }, h('span', { class: 'dot on' }), t('common.running')) : null,
      a.platform ? h('span', { class: 'pill plat' }, plat(a)) : null, h('span', { class: 'pill' }, icon(catOf(a)[1]), catOf(a)[0]),
      a.hidden ? h('span', { class: 'pill' }, icon('eyeoff'), t('apps.hidden')) : null].filter(Boolean));
    acts.replaceChildren(
      on ? h('button', { class: 'btn danger-o', type: 'button', onclick: () => closeApp(a, setStatus) }, icon('xcircle'), t('apps.close.' + (CAT[a.category] ? a.category : 'app')))
        : h('button', { class: 'btn primary', type: 'button', onclick: () => launchApp(a, setStatus) }, icon('play'), t('apps.launch')));
    if (status.classList.contains('busy') && status.textContent === (on ? t('apps.opening') : t('apps.closing'))) setStatus(on ? t('apps.running_ps5') : t('apps.closed'), 'ok');
    for (const b of acts.querySelectorAll('button')) b.disabled = status.classList.contains('busy');
  };
  const pills = h('div', { class: 'pills' });
  const info = h('div', { class: 'list kv' }, Array.from({ length: 4 }, () => h('div', { class: 'row' }, h('span', { class: 'tx' }, h('span', { class: 'sk ln' }), h('span', { class: 'sk ln2' })))));
  const params = h('div');
  const body = h('div', { class: 'appd' },
    h('div', { class: 'top' }, art(a, 'art big'), h('div', { class: 'tx' }, h('p', { class: 'id mono', text: a.title_id }), pills)),
    acts, prog, status, info, params);
  const fill = (d) => {
    const keys = [...Object.keys(LABELS).filter((k) => k in d), ...Object.keys(d).filter((k) => !(k in LABELS) && !SKIP.has(k))];
    clear(info, keys.map((k) => {
      const r = kvRow(LABELS[k] || k, show(k, d[k]));
      if (k === 'platform' && d[k]) clear(r.querySelector('.v'), platformGlyph(d[k]));
      return r;
    }));
    const p = flat(d.param);
    clear(params, p.length ? [h('p', { class: 'hdr', text: a.platform === 'ps4' ? 'param.sfo' : 'param.json' }), h('div', { class: 'list kv' }, p.map(([k, v]) => kvRow(k, v)))] : null);
  };
  paintActs();
  watchers.add(paintActs);
  openSheet({ title: a.title || a.title_id, body, dismiss: null, onOpen: (c, sheet) => { sheet.classList.add('appsh'); sheet.prepend(sheetArt(a)); } }).then(() => watchers.delete(paintActs));
  get(`/apps/${enc(a.title_id)}`).then((d) => { a = { ...a, ...d }; fill(d); paintActs(); }).catch((e) => { fill(a); fail(e); });
}

// --- view ---------------------------------------------------------------------

function build() {
  head = pageHead({ title: t('apps.title'), sub: ' ' });
  search = h('input', { class: 'field', type: 'search', placeholder: t('apps.search'), 'aria-label': t('apps.search.aria'), autocomplete: 'off', spellcheck: 'false',
    oninput: () => { query = search.value; paintGrid(); } });
  const sortLabel = h('span', { class: 'lbl', text: t('apps.sort.name') });
  sortBtn = h('button', { class: 'btn outline', type: 'button', 'aria-label': t('apps.sort'), onclick: async () => {
    const v = await chooseSheet({ title: t('apps.sort.by'), options: SORTS, value: sort });
    if (v === undefined) return;
    sort = v;
    sortLabel.textContent = SORTS.find((s) => s.value === v).label;
    paintGrid();
  } }, icon('sort'), sortLabel);
  chips = h('div', { class: 'chips', role: 'tablist', 'aria-label': t('apps.filter') });
  runBox = h('div', { class: 'section runbox', hidden: true });
  grid = h('div', { class: 'apps' });
  el = h('div', null,
    h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: () => go('console'), 'aria-label': t('common.back') }, icon('back'), t('tab.console'))),
    head,
    h('div', { class: 'logbar' }, search, sortBtn,
      h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('apps.rescan'), title: t('apps.rescan'), onclick: () => load(true) }, icon('refresh'))),
    chips, runBox, grid);
  on('app', (d) => { if (items) setRunning(d.running ? d : null); });
  on('resync', () => { if (el.isConnected) load(); });
}

// The same element every time, so search, filter and scroll survive redraws of the Console tab.
export function appsView() {
  if (!el) build();
  if (!items || !el.isConnected) load();
  return el;
}

// "Games & apps" row for the Console page.
export const appsRow = () => row({ ic: 'grid', t: t('apps.title'), s: t('apps.row.sub'), tap: () => go('console', 'apps'), end: icon('chev', 'i chev') });
