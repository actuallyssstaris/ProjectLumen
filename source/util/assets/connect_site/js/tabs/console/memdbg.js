// Memory Debugger (#/console/memdbg): find a value of the running game by scanning and narrowing, keep it in a table,
// change or freeze it, look at its memory. Backend: source/memdbg/server/API.md (version 1). Nothing here writes to the game
// except a value the user edits and an entry the user froze. Polling: one 1 s tick for what is on screen, paused while
// the page is hidden; a running job is asked every 400 ms; the process list every 5 s.
import { h, icon, clear, row, empty, errorState, switchEl, setSwitch, copyText, debounce } from '../../ui/dom.js';
import { pageHead, sectionLabel, helpNote, segmented, thumb } from '../../ui/kit.js';
import { platformGlyph } from '../../ui/platform.js';
import { api, ApiError, enc } from '../../api.js';
import { go } from '../../router.js';
import { toast, toastErr } from '../../ui/toast.js';
import { openSheet, confirmSheet, chooseSheet, promptSheet, actionSheet } from '../../ui/sheet.js';
import { t, fmtNum, fmtBytes, fmtPct } from '../../i18n.js';
import { wide, choose, menuAt, drop, sec, triBox, editCell, tick as cbox, setTick } from './memdbg_desk.js';
import { fi } from '../files/kinds.js';

const SIZE = { i8: 1, u8: 1, i16: 2, u16: 2, i32: 4, u32: 4, i64: 8, u64: 8, f32: 4, f64: 8 };
const TYPES = [...Object.keys(SIZE), 'bytes', 'utf8', 'utf16'];
const INT = {
  i8: [-128n, 127n], u8: [0n, 255n], i16: [-32768n, 32767n], u16: [0n, 65535n], i32: [-(1n << 31n), (1n << 31n) - 1n],
  u32: [0n, (1n << 32n) - 1n], i64: [-(1n << 63n), (1n << 63n) - 1n], u64: [0n, (1n << 64n) - 1n],
};
const FIRST = ['exact', 'not', 'greater', 'less', 'between', 'unknown'];
const NEXT = ['exact', 'not', 'greater', 'less', 'between', 'changed', 'unchanged', 'increased', 'decreased', 'increased_by', 'decreased_by'];
const RAW_NEXT = ['exact', 'not', 'changed', 'unchanged']; // bytes and text have no order
const TAKES_VALUE = new Set(['exact', 'not', 'greater', 'less', 'between', 'increased_by', 'decreased_by']);
// applied by the server in one request: a PS4 game has thousands of unnamed mappings, names cannot pick game data
const PRESETS = { game: { writable: true, executable: false, graphics: false, system: false }, writable: { writable: true, graphics: false }, code: { executable: true }, all: {} };
const FREEZE = ['exact', 'never_decrease', 'never_increase'];
const ALIGN = [0, 1, 2, 4, 8, 16]; // desktop: 0 = the type's own size (no alignment sent)
const PANES = ['scan', 'table', 'mem', 'find'];
const DEPTHS = [1, 2, 3, 4, 5]; // pointer paths: every level is one more pass over the memory
// MAX_SEL: one page of the API's results (capped at 1000); the backend's table holds 1024 entries
const VIEW_ROWS = 16, PAGE = 50, MAX_SEL = 1000, STORE = 'ak.memdbg';

const state = {
  root: null, timer: 0, ticks: 0, fails: 0, ticking: false, manual: false, booting: null, gamesDrawn: 0, desk: false,
  procs: [], proc: null, session: '', regions: [], pane: 'scan',
  // desktop only: lo/hi (start/end fields), flags (preset 'flags': protection boxes changed by hand), tab, hist (this session's scan steps)
  scan: { type: 'i32', compare: 'exact', value: '', value2: '', preset: 'game', range: null, every: false, status: null, has: false, busy: false, undo: false, sel: new Map(),
    lo: '', hi: '', flags: null, tab: 'res', hist: [], pending: null, align: 0, tol: '' },
  table: { items: [], sel: new Set(), busy: new Set() },
  view: { base: null, sel: null, cols: 8, rows: VIEW_ROWS, live: true, bytes: null, ok: null, tab: 'hex', sort: ['start', 1] },
  find: { kind: 'pattern', pattern: '', text: '', encoding: 'utf8', cs: false, target: '', span: '0x1000', preset: 'game', status: null, busy: false, ran: '', sel: new Map(),
    lo: '', hi: '', flags: null, depth: 3, pp: { preset: 'game', range: null, lo: '', hi: '', flags: null } }, // pp: where pointer paths look
  rg: { q: '', preset: 'all', hide: false, sort: ['start', 1], view: 'regions' }, // desktop Regions screen; view: regions or modules
  offline: false, mods: null, modules: [],
};
let ui = null; // the panes of the page drawn last

// --- backend ------------------------------------------------------------------------------------

// The HEN serves the Memory Debugger's API under /api/v1/memdbg in the site's envelope (connect/api/memdbg.cpp).
const call = (method, path, body) => api(method, '/memdbg' + path, body);
const sid = () => enc(state.session);
const withSession = (body = {}) => ({ session: state.session, ...body });

// --- values and addresses -----------------------------------------------------------------------

const isNum = (type) => type in SIZE;
const hex = (n) => '0x' + n.toString(16);
// A value as the backend sent it; bytes come as plain hex and read better in pairs.
const show = (v, type) => (v == null ? '??' : type === 'bytes' ? (String(v).match(/../g) || []).join(' ').toUpperCase() : String(v));
const typeName = (type) => t('memdbg.type.' + type);
const vis = (el) => !!el && el.offsetParent !== null;
const alive = () => !!state.root && state.root.isConnected;

// '' or why this text is not a value of that type.
function checkValue(type, text) {
  const s = String(text).trim();
  if (!s) return t('memdbg.value.empty');
  if (type in INT) {
    if (!/^-?(0x[0-9a-f]+|\d+)$/i.test(s)) return t('memdbg.value.int');
    const v = s[0] === '-' ? -BigInt(s.slice(1)) : BigInt(s);
    if (/^0x/i.test(s) && v < 1n << BigInt(8 * SIZE[type])) return ''; // hex may spell the bit pattern of a signed type
    return v < INT[type][0] || v > INT[type][1] ? t('memdbg.value.range', { min: String(INT[type][0]), max: String(INT[type][1]) }) : '';
  }
  if (type === 'f32' || type === 'f64') return Number.isFinite(Number(s)) ? '' : t('memdbg.value.float');
  if (type === 'bytes') return /^([0-9a-f]{2}\s*)+$/i.test(s) ? '' : t('memdbg.value.bytes');
  return '';
}
// Values go out as the text the user typed: the backend needs the decimals of a float as typed.
const wire = (type, text) => (type === 'utf8' || type === 'utf16' ? String(text) : String(text).trim());
const byteLength = (type, text) =>
  (type === 'utf8' ? new TextEncoder().encode(text).length : type === 'utf16' ? text.length * 2 : type === 'bytes' ? text.replace(/\s/g, '').length / 2 : SIZE[type]);

const regionAt = (address) => state.regions.find((r) => address >= r.start && address < r.end);
// "libc.prx+0x2a000 · rw-": from the module's first segment, as the backend's "module" text counts it
function describe(address) {
  const d = modOff(address);
  return d.r ? `${d.text.replace(' + ', '+')} · ${d.r.protection}` : t('memdbg.mem.unmapped');
}
function moduleRegion(name) {
  const n = name.toLowerCase(), want = n === 'eboot' || n === 'eboot.bin' ? 'executable' : n;
  return state.regions.find((x) => x.name.toLowerCase() === want) || state.regions.find((x) => x.name.toLowerCase().split('.')[0] === want);
}
const moduleStart = (name) => { const r = moduleRegion(name); return r ? r.start : null; };
// The executable or a library, as the backend tells them (view.hpp region_kind): where a pointer path may start.
const isModule = (name) => /^(executable|eboot\.bin)$|\.(s?prx|so)$/i.test(name);
// "eboot+0x1a2b0", "libc.prx + 4096" -> {module (the region's own name), base}: an address that is the same after the
// game is started again. null for any other expression.
function modulePart(src) {
  const m = /^\s*"?([^\s"+[\]()-][^"+[\]()]*?)"?\s*\+\s*(0x[0-9a-f]+|\d+)\s*$/i.exec(String(src));
  const r = m && !/^(0x[0-9a-f]+|\d+)$/i.test(m[1]) && moduleRegion(m[1]);
  return r && isModule(r.name) ? { module: r.name, base: hex(BigInt(m[2])) } : null;
}
const nRegions = (n) => `${fmtNum(n)} ${t('memdbg.dk.regions.n', { n })}`; // "3 regions"
const regionOf = (r) => ({ ...r, name: r.name || '', start: BigInt(r.start), end: BigInt(r.end) });
// The memory map read again (a game loads libraries as it runs), and the modules made of it.
async function loadMap() {
  const regs = await call('GET', `/regions?session=${sid()}`), mods = await call('GET', `/modules?session=${sid()}`);
  state.regions = regs.map(regionOf);
  state.modules = mods.map((m) => ({ ...m, start: BigInt(m.base), end: BigInt(m.end), module: true }));
}

// Desktop Detail: module + offset from the module's first segment (the lowest start of all regions of that name), else
// region start + offset. mod: a named module. Regions are searched sorted by start, rebuilt when the list changes.
function modOff(address) {
  const a = BigInt(address);
  if (!state.mods || state.mods.src !== state.regions) {
    const list = [...state.regions].sort((x, y) => (x.start < y.start ? -1 : x.start > y.start ? 1 : 0)), base = new Map();
    for (const r of list) if (r.name && !base.has(r.name)) base.set(r.name, r.start);
    state.mods = { src: state.regions, list, base };
  }
  const { list, base } = state.mods;
  for (let lo = 0, hi = list.length - 1; lo <= hi;) {
    const m = (lo + hi) >> 1, r = list[m];
    if (a < r.start) hi = m - 1;
    else if (a >= r.end) lo = m + 1;
    else return r.name ? { text: `${r.name} + ${hex(a - base.get(r.name))}`, mod: true, r } : { text: `${hex(r.start)} + ${hex(a - r.start)}`, mod: false, r };
  }
  return { text: '—', mod: false, r: null };
}
// 0x200A3C48: upper-case digits after a lower-case 0x
const addrText = (a) => '0x' + String(a).replace(/^0x/i, '').toUpperCase();
const shortType = (type) => typeName(type).replace(/\s*[(（]\s*\d[^)）]*[)）]\s*$/, ''); // "Int32 (4 bytes)" -> "Int32"; "Text (UTF-8)" stays
// the console's own mappings, as the API's regions.system rule tells them
const isSystem = (r) => r.name === 'stack guard' || (/^\/?Sce/.test(r.name) && !/Heap|Tls/.test(r.name));

// Go-to expressions, as the backend's own (view.hpp): terms joined by + or -, 0x hex, decimal, a module name,
// [expr] = the pointer stored there. A bare word of hex digits that is no module is read as hex.
async function evalExpr(src) {
  const toks = String(src).match(/"[^"]*"|[\w.:]+|[-+[\]()]/g) || [];
  const bad = () => new Error(t('memdbg.expr.bad'));
  if (!toks.length || toks.join('') !== String(src).replace(/\s+/g, '')) throw bad();
  let i = 0;
  const word = (k) => {
    if (/^(0x[0-9a-f]+|\d+)$/i.test(k)) return BigInt(k);
    const start = moduleStart(k.replace(/^"|"$/g, ''));
    if (start != null) return start;
    if (/^[0-9a-f]+$/i.test(k)) return BigInt('0x' + k);
    throw new Error(t('memdbg.expr.unknown', { name: k }));
  };
  const deref = async (a) => {
    const d = await call('POST', '/read', withSession({ address: hex(a), size: 8 }));
    if (!(d.readable || []).some(([o, n]) => o === 0 && n >= 8)) throw new Error(t('memdbg.expr.unreadable', { address: hex(a) }));
    return new DataView(bytesOf(d.hex).buffer).getBigUint64(0, true);
  };
  const atom = async () => {
    const k = toks[i++];
    if (k === '[' || k === '(') {
      const a = await sum();
      if (toks[i++] !== (k === '[' ? ']' : ')')) throw bad();
      return k === '[' ? deref(a) : a;
    }
    if (k === '-') return -(await atom());
    if (k === undefined || /^[+\])]$/.test(k)) throw bad();
    return word(k);
  };
  const sum = async () => {
    let a = await atom();
    while (toks[i] === '+' || toks[i] === '-') { const op = toks[i++], b = await atom(); a = op === '+' ? a + b : a - b; }
    return a;
  };
  const v = await sum();
  if (i < toks.length || v < 0n || v >= 1n << 64n) throw bad();
  return v;
}
const bytesOf = (text) => Uint8Array.from(String(text).replace(/\s/g, '').match(/../g) || [], (b) => parseInt(b, 16));

// --- small controls -----------------------------------------------------------------------------

const crumb = (label, to) => h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', 'aria-label': t('common.back'), onclick: to }, icon('back'), label));

// A labelled button that opens the site's choice sheet. options: [{value, label, sub}].
function pick({ label, options, value, onChange, disabled }) {
  const cur = () => (options.find((o) => o.value === value) || options[0]).label;
  const v = h('span', { class: 'v', text: cur() });
  return h('button', { class: 'mdbg-pick', type: 'button', disabled: !!disabled, 'aria-haspopup': 'dialog', onclick: async () => {
    const x = await chooseSheet({ title: label, options, value });
    if (x === undefined || x === value) return;
    value = x;
    v.textContent = cur();
    onChange(x);
  } }, h('span', { class: 'k', text: label }), v, icon('chev', 'i chev'));
}

// bare: no visible label (desktop: a section band names it).
function field({ label, value, oninput, placeholder, onenter, disabled, bare }) {
  const input = h('input', { class: 'field mono', type: 'text', placeholder: placeholder || '', autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false', disabled: !!disabled,
    'aria-label': bare ? label : null, oninput: () => oninput(input.value), onkeydown: (e) => { if (e.key === 'Enter' && onenter) onenter(); } });
  input.value = value || '';
  return h('label', { class: state.desk ? 'fm-fl' : 'mdbg-f' }, bare ? null : h('span', { class: 'k', text: label }), input);
}

const tickBox = (on, label, toggle) => h('button', { class: 'tick', type: 'button', role: 'checkbox', 'aria-checked': String(on), 'aria-label': label, onclick: toggle }, icon(on ? 'checkbox' : 'uncheck'));

// Progress of a background job with its Cancel button. text: instead of "x % · n found · s".
function runBar(s, cancel, text) {
  return h('div', { class: 'mdbg-job', role: 'status' },
    h('div', { class: 'prog', role: 'progressbar', 'aria-valuemin': '0', 'aria-valuemax': '100', 'aria-valuenow': String(Math.round((s.progress || 0) * 100)) },
      h('i', { style: { transform: `scaleX(${s.progress || 0})` } })),
    h('p', { class: 'mono', text: text || t('memdbg.job.running', { pct: fmtPct(s.progress || 0), count: fmtNum(s.count || 0), s: ((s.elapsedMs || 0) / 1000).toFixed(1) }) }),
    h('button', { class: 'btn outline sm', type: 'button', onclick: cancel }, icon('stop'), t('common.cancel')));
}

// A result set that was cut short. covered (0..1): the first scan kept all the results that fit and stopped there, so the
// memory after that point was never looked at; without it only the list is cut.
const cutBadge = (s) => (s.covered < 1 ? h('span', { class: 'badge warn', title: t('memdbg.covered.help'), text: t('memdbg.covered', { pct: fmtPct(s.covered) }) })
  : h('span', { class: 'badge warn', text: t('memdbg.truncated') }));

// Asks a job's state until it stops running. done(status) or done(null, error).
function follow(kind, done) {
  const step = async () => {
    if (!alive() || !state.session) return;
    let s;
    try { s = await call('GET', `/${kind}/status?session=${sid()}`); } catch (e) { done(null, e); return; }
    done(s);
    if (s.state === 'running') setTimeout(step, 400);
  };
  step();
}

// A list of any length: only the rows in view exist, pages of 50 are fetched as they scroll in. A browser caps an
// element's height, so past 8 million px the scroll position maps to the row index instead of 1:1.
// Desktop: rowRem (row height), head may hold nodes (the select-all box), keys {' ', Enter}(item, i, row) on the row under
// the cursor (arrows, Page Up/Down, Home/End move it), onDraw(first, last, count) after each draw; get(i): rows held in the page.
function hitList({ label, head, fetch, render, rowRem = 2.75, keys, onDraw, get }) {
  const pad = h('div', { class: keys ? 'pad fm-list rows' : 'pad' });
  const box = h('div', { class: 'mdbg-hits', role: 'list', tabindex: '0', 'aria-label': label }, pad);
  const el = h('div', { class: 'mdbg-res c' + head.length, hidden: true },
    h('div', { class: keys ? 'fm-lh' : 'mdbg-hd', 'aria-hidden': head.some((x) => x instanceof Node) ? null : 'true' }, head.map((x) => (x instanceof Node ? x : h('span', { text: x })))), box);
  const pages = new Map();
  let count = 0, gen = 0, rowH = 44, scrolled = 0, cur = -1;
  const top = () => {
    const full = count * rowH, view = box.clientHeight;
    if (full <= pad.offsetHeight + 1) return Math.floor(box.scrollTop / rowH);
    return Math.floor((box.scrollTop / Math.max(1, pad.offsetHeight - view)) * Math.max(0, count - Math.floor(view / rowH)));
  };
  const span = () => { const a = Math.min(top(), Math.max(0, count - 1)); return [a, Math.min(count, a + Math.ceil(box.clientHeight / rowH) + 1)]; };
  function draw() {
    const [a, b] = span(), exact = count * rowH <= pad.offsetHeight + 1, y0 = exact ? a * rowH : box.scrollTop;
    const rows = [];
    for (let i = a; i < b; i++) {
      const page = pages.get(Math.floor(i / PAGE)), item = get ? get(i) : page && page[i % PAGE];
      const r = item ? render(item, i) : h('div', { class: 'mdbg-hit' + (keys ? ' fm-r' : '') }, h('span', { class: 'sk ln' }));
      if (i === cur) r.classList.add('cur');
      r.style.transform = `translateY(${y0 + (i - a) * rowH}px)`;
      r.setAttribute('role', 'listitem');
      r.setAttribute('aria-posinset', String(i + 1));
      r.setAttribute('aria-setsize', String(count));
      rows.push(r);
    }
    pad.replaceChildren(...rows);
    if (onDraw) onDraw(a, Math.min(count, a + Math.floor(box.clientHeight / rowH)), count);
  }
  async function load(force) {
    const [a, b] = span(), mine = gen;
    if (!count || get) return;
    const want = [];
    for (let p = Math.floor(a / PAGE); p <= Math.floor((b - 1) / PAGE); p++) if (force || !pages.has(p)) want.push(p);
    for (const p of want) {
      const d = await fetch(p * PAGE, PAGE);
      if (mine !== gen) return;
      pages.set(p, d.items || []);
    }
    for (const p of pages.keys()) if (Math.abs(p - Math.floor(a / PAGE)) > 8) pages.delete(p); // keep a few screens, not millions of rows
    if (want.length) draw();
  }
  const later = debounce(() => load(false).catch(toastErr), 90);
  box.addEventListener('scroll', () => { scrolled = Date.now(); draw(); later(); });
  // the cursor row into view: 1:1 below the height cap, else by the same ratio as top()
  const see = (i) => {
    const view = box.clientHeight;
    if (count * rowH <= pad.offsetHeight + 1) box.scrollTop = Math.min(i * rowH, Math.max(box.scrollTop, (i + 1) * rowH - view));
    else box.scrollTop = (i / Math.max(1, count - Math.floor(view / rowH))) * Math.max(0, pad.offsetHeight - view);
  };
  if (keys) box.addEventListener('keydown', (e) => {
    if (e.target !== box || !count || e.altKey || e.ctrlKey || e.metaKey) return;
    const step = Math.max(1, Math.floor(box.clientHeight / rowH) - 1);
    const to = { ArrowDown: cur + 1, ArrowUp: cur - 1, PageDown: cur + step, PageUp: cur - step, Home: 0, End: count - 1 }[e.key];
    if (to !== undefined) { e.preventDefault(); cur = Math.max(0, Math.min(count - 1, to)); see(cur); draw(); later(); return; }
    const page = pages.get(Math.floor(cur / PAGE)), item = get ? get(cur) : page && page[cur % PAGE];
    if (item && keys[e.key]) { e.preventDefault(); keys[e.key](item, cur, pad.querySelector('.cur')); }
  });
  return {
    el, box, draw,
    show: () => { draw(); later(); },
    count: () => count,
    // the cursor on row i without drawing the rows again (a menu may still hold one of them)
    focus(i) { cur = i; for (const r of pad.children) r.classList.toggle('cur', +r.getAttribute('aria-posinset') === i + 1); box.focus({ preventScroll: true }); },
    reset(n) {
      count = n; gen++; pages.clear(); cur = -1;
      rowH = rowRem * parseFloat(getComputedStyle(document.documentElement).fontSize);
      el.hidden = !n;
      pad.style.height = Math.min(n * rowH, 8e6) + 'px';
      box.scrollTop = 0;
      draw();
      return load(false).catch(toastErr);
    },
    // live values of the rows in view; not while the list is being scrolled or a value is being typed in it
    refresh: () => (Date.now() - scrolled < 400 || pad.querySelector('input') ? null : load(true)),
  };
}

// --- attach -------------------------------------------------------------------------------------

const remember = () => { try { sessionStorage.setItem(STORE, JSON.stringify({ session: state.session, pid: state.proc && state.proc.pid })); } catch { /* this visit only */ } };
const remembered = () => { try { return JSON.parse(sessionStorage.getItem(STORE) || 'null'); } catch { return null; } };
const frozen = () => state.table.items.filter((e) => e.frozen);
const procTitle = (p) => p.titleId || p.name;
const platformOf = (p) => (/^CUSA/.test(p.titleId) ? 'ps4' : /^PPSA/.test(p.titleId) ? 'ps5' : '');
// The installed title's icon from the apps API (as the Console page); system processes (NPXS, none) keep a neutral chip.
// NPXS: the system's own processes (SceShellUI, SceCdlgApp...), never a game to attach to by itself
const isGame = (p) => !!p.titleId && !/^NPXS/.test(p.titleId);
const procArt = (p, cls) => thumb(isGame(p) ? '/api/v1/apps/' + enc(p.titleId) + '/icon' : '', platformOf(p) ? 'pad' : 'chip', cls);
const procName = (p) => h('span', { class: 'mdbg-pn' }, h('span', { text: procTitle(p) }), platformOf(p) ? platformGlyph(platformOf(p)) : null);

function drawAttach(err) {
  const box = ui.attach;
  ui.body.hidden = !state.session;
  if (ui.top) { ui.top(); box.hidden = !!state.session && !err; } // desktop: the toolbar shows the process
  if (err) { clear(box, h('div', { class: 'list' }, errorState(err, boot))); return; }
  if (!state.session) {
    const games = state.procs.filter(isGame);
    state.gamesDrawn = games.length;
    clear(box, h('div', { class: 'list' }, empty('pad', games.length ? t('memdbg.attach.detached') : t('memdbg.attach.none'), games.length ? t('memdbg.attach.detached.text') : t('memdbg.attach.none.text'),
      h('div', { class: 'mdbg-acts' },
        games.length ? h('button', { class: 'btn primary', type: 'button', onclick: () => attach(games[0]).catch(toastErr) }, icon('plug'), t('memdbg.attach.to', { name: procTitle(games[0]) })) : null,
        h('button', { class: 'btn outline', type: 'button', onclick: chooseProcess }, t('memdbg.attach.choose'))))));
    return;
  }
  if (ui.top) return;
  const p = state.proc;
  clear(box, h('div', { class: 'tsum' }, procArt(p, 'lg'),
    h('div', { class: 'tx' }, h('p', { class: 't' }, procName(p)),
      h('p', { class: 'muted', text: [p.titleId && p.name, t('memdbg.attach.pid', { pid: p.pid }), t('memdbg.attach.regions', { n: state.regions.length })].filter(Boolean).join(' · ') }),
      h('span', { class: 'pill ok' }, h('span', { class: 'dot on' }), t('memdbg.attach.attached'))),
    h('button', { class: 'btn outline sm', type: 'button', onclick: chooseProcess }, t('memdbg.attach.change'))));
}

async function chooseProcess() {
  try { state.procs = await call('GET', '/processes'); } catch (e) { toastErr(e); return; }
  const v = await procSheet();
  if (v === undefined || (state.proc && v === String(state.proc.pid))) return;
  const n = frozen().length;
  if (n && !(await confirmSheet({ title: t('memdbg.attach.leave', { n }), text: t('memdbg.attach.leave.text'), ok: t('common.continue') }))) return;
  try {
    const old = state.session && withSession();
    if (v === 'detach') return await detach();
    await attach(state.procs.find((p) => String(p.pid) === v));
    if (old) await call('POST', '/detach', old); // the backend keeps 4 sessions at most
  } catch (e) { toastErr(e); }
}

// chooseSheet with each process's icon and platform in front.
function procSheet() {
  const cur = state.proc ? String(state.proc.pid) : '';
  let closeFn;
  const opt = (value, lead, label, sub) => h('button', { class: 'row tap', type: 'button', role: 'radio', 'aria-checked': String(value === cur), autofocus: value === cur || null, onclick: () => closeFn(value) },
    lead, h('span', { class: 'tx' }, h('span', { class: 't' }, label), h('span', { class: 's', text: sub })), icon('check', 'i chk'));
  const list = h('div', { class: 'list opts', role: 'radiogroup' },
    state.procs.filter(isGame).map((p) => opt(String(p.pid), procArt(p), procName(p), [p.titleId && p.name, t('memdbg.attach.pid', { pid: p.pid })].filter(Boolean).join(' · '))),
    state.session ? opt('detach', h('span', { class: 'art thumb none' }, icon('plug')), t('memdbg.attach.detach'), t('memdbg.attach.detach.sub')) : null);
  return openSheet({ title: t('memdbg.attach.choose'), text: t('memdbg.attach.choose.text'), body: list, onOpen: (c) => { closeFn = c; } });
}

async function detach() {
  const body = withSession();
  dropSession();
  state.manual = true; // the user left: no automatic attach until they pick a process again
  drawAttach();
  await call('POST', '/detach', body);
}

function dropSession() {
  state.session = '';
  state.proc = null;
  state.table.items = [];
  state.modules = [];
  state.table.sel.clear();
  Object.assign(state.scan, { has: false, busy: false, undo: false, status: null, hist: [], pending: null });
  state.scan.sel.clear();
  Object.assign(state.view, { base: null, sel: null, bytes: null });
  Object.assign(state.find, { status: null, busy: false, ran: '' });
  state.find.sel.clear();
  try { sessionStorage.removeItem(STORE); } catch { /* nothing kept */ }
}

async function adopt(proc, session) {
  state.session = session;
  state.proc = proc;
  state.manual = false;
  remember();
  state.regions = (await call('GET', `/regions?session=${sid()}`)).map(regionOf);
  await redrawSession();
  if (state.desk && state.pane === 'regions') ui.regions.show();
}

async function attach(p) {
  const d = await call('POST', '/attach', { pid: p.pid });
  dropSession();
  await adopt({ pid: d.pid ?? p.pid, name: d.name || p.name, titleId: d.titleId || p.titleId || '' }, d.session);
}

// The game in front: the API lists games first. A session that exists for it is taken up again (its scan and table live
// in the backend, and the backend keeps 4 sessions at most): this tab's own first, else the newest one.
async function boot() {
  try {
    const [info, procs] = [await call('GET', '/info'), await call('GET', '/processes')];
    state.procs = procs;
    const open = info.sessions || [], old = remembered();
    const mine = old && open.find((x) => x.session === old.session);
    const game = procs.find(isGame);
    const shared = mine || (game && !state.manual && [...open].reverse().find((x) => x.pid === game.pid));
    state.offline = false;
    if (shared) await adopt({ pid: shared.pid, name: shared.name, titleId: shared.titleId || '' }, shared.session);
    else if (game && !state.manual) await attach(game);
    else drawAttach();
  } catch (e) { state.offline = true; dropSession(); drawAttach(e); }
}

async function watchGame() {
  state.procs = await call('GET', '/processes');
  if (state.session && !state.procs.some((p) => p.pid === state.proc.pid)) {
    toast(t('memdbg.attach.closed', { name: procTitle(state.proc) }));
    dropSession();
    drawAttach();
  } else if (!state.session && !state.manual && state.procs.some(isGame)) await boot();
  else if (!state.session && state.procs.filter(isGame).length !== state.gamesDrawn) drawAttach();
}

async function tick() {
  if (!alive()) { clearInterval(state.timer); state.timer = 0; return; }
  if (document.hidden || state.ticking || !vis(state.root)) return;
  state.ticking = true;
  state.ticks++;
  try {
    if (state.ticks % 5 === 0) await watchGame();
    if (state.session) {
      if (vis(ui.scan.hits.box) && state.scan.has && !state.scan.busy) await ui.scan.hits.refresh();
      if (vis(ui.table.list) && state.table.items.length ? true : (vis(ui.table.list) || frozen().length) && state.ticks % 5 === 0) await ui.table.load();
      if (vis(ui.mem.el)) await ui.mem.tick();
    }
    state.fails = 0;
    state.offline = false;
  } catch (e) {
    state.offline = true;
    if (++state.fails === 3) { dropSession(); drawAttach(e); } // the backend went away or forgot the session
  } finally {
    state.ticking = false;
    if (ui.top) ui.top();
  }
}

// --- selection ----------------------------------------------------------------------------------

// Above a list, in the flow (it never covers a row): select all or none, the count, the actions in one sheet.
// sel: a Set or Map; total(): rows in the list; selectAll(): fills sel; actions(): actionSheet items with run().
// ticks: more select-all boxes kept in step (a desktop table's header box).
function selBar({ sel, total, selectAll, actions, redraw }) {
  const el = h('div', { class: 'mdbg-sel', role: 'toolbar', 'aria-label': t('memdbg.results'), hidden: true });
  const ticks = [];
  let busy = '';
  const full = () => sel.size > 0 && sel.size >= Math.min(total(), MAX_SEL);
  async function toggleAll() {
    if (busy) return;
    if (full()) sel.clear();
    else { try { await selectAll(); } catch (e) { toastErr(e); } }
    redraw();
  }
  function draw() {
    const n = sel.size, all = full(), st = all ? 'true' : n ? 'mixed' : 'false';
    el.hidden = state.desk ? !n : !total();
    for (const b of ticks) { setTick(b, all || (n ? 'mixed' : false)); b.disabled = !!busy || !total(); }
    // desktop: the Files toolbar's selection group, the count and each action as an icon button (select-all is the header's box)
    if (state.desk) {
      el.className = 'grp sel';
      clear(el, h('span', { class: 'cnt', role: 'status', text: busy || t('memdbg.selected', { n }) }),
        n ? actions().filter(Boolean).map((a) => h('button', { class: 'btn ghost icon sm' + (a.danger ? ' dng' : ''), type: 'button', disabled: !!busy, 'aria-label': a.label, title: a.label, onclick: () => act(a) }, icon(a.icon))) : null,
        n && !busy ? h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('memdbg.sel.clear'), title: t('memdbg.sel.clear'), onclick: () => { sel.clear(); redraw(); } }, icon('x')) : null);
      return;
    }
    clear(el,
      h('button', { class: 'mdbg-all', type: 'button', role: 'checkbox', 'aria-checked': st, disabled: !!busy, onclick: toggleAll },
        icon(all ? 'checkbox' : 'uncheck'), h('span', { class: 'n', role: 'status', text: busy || (n ? t('memdbg.selected', { n }) : t('memdbg.sel.all')) })),
      n ? h('button', { class: 'btn primary sm', type: 'button', disabled: !!busy, 'aria-haspopup': 'dialog', onclick: menu }, t('memdbg.sel.actions')) : null,
      n && !busy ? h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('memdbg.sel.clear'), title: t('memdbg.sel.clear'), onclick: () => { sel.clear(); redraw(); } }, icon('x')) : null);
  }
  async function menu() {
    const items = actions().filter(Boolean);
    const v = await actionSheet({ title: t('memdbg.selected', { n: sel.size }), items });
    const a = items.find((x) => x.value === v);
    if (a) await act(a);
  }
  async function act(a) {
    try { await a.run(); } catch (e) { toastErr(e); }
    busy = '';
    redraw();
  }
  return { el, draw, ticks, toggleAll, step: (i, n) => { busy = `${i} / ${n}`; draw(); } };
}

// A select-all box for a desktop table header, kept in step by selBar (sb.ticks).
const headTick = (sb) => cbox(false, t('memdbg.sel.all'), () => sb().toggleAll());

// The first MAX_SEL results of a scan or search, in one request.
async function selectHits(kind, sel, count) {
  const d = await call('GET', `/${kind}/results?session=${sid()}&offset=0&limit=${MAX_SEL}`);
  for (const item of d.items || []) sel.set(item.address, item);
  if (count > MAX_SEL) toast(t('memdbg.sel.capped', { n: fmtNum(MAX_SEL), total: fmtNum(count) }));
}

// What a selection of hits can do. entryOf(item) -> a table entry; type: what one value is written as (null: no write).
// Adding and freezing go through the table: one import, then one PATCH per entry to freeze it.
function hitActions({ sel, bar, entryOf, type }) {
  const addresses = () => [...sel.keys()];
  async function add() {
    const entries = [...sel.values()].map(entryOf);
    const d = await call('POST', '/table/import', { session: state.session, version: 1, entries });
    toast(t('memdbg.hit.added', { n: d.imported }), 'ok');
    sel.clear();
    await ui.table.load();
    return d.imported;
  }
  async function write() {
    const v = await promptSheet({ title: t('memdbg.bulk.write.title', { n: sel.size }), ok: t('common.continue'), validate: (x) => checkValue(type, x) });
    if (v === undefined) return;
    const list = addresses(), ro = list.find((a) => { const r = regionAt(BigInt(a)); return !r || !r.protection.includes('w'); });
    if (ro && !(await confirmSheet({ title: t('memdbg.write.code'), text: t('memdbg.write.code.text', { where: describe(BigInt(ro)) }), ok: t('common.continue'), danger: true }))) return;
    if (!(await confirmSheet({ title: t('memdbg.bulk.confirm', { n: list.length, value: v }), text: t('memdbg.bulk.confirm.text'), ok: t('memdbg.write.ok'), danger: true }))) return;
    let failed = 0;
    for (const [i, address] of list.entries()) {
      bar.step(i + 1, list.length);
      const body = type === 'bytes' ? { address, hex: v.trim() } : { address, type, value: wire(type, v) };
      await call('POST', '/write', withSession(body)).catch(() => { failed++; });
    }
    toast(failed ? t('memdbg.bulk.failed', { n: failed }) : t('memdbg.bulk.done', { n: list.length }), failed ? 'err' : 'ok');
  }
  async function freeze() {
    const n = sel.size;
    if (!(await confirmSheet({ title: t('memdbg.bulk.freeze.title', { n }), text: t('memdbg.bulk.freeze.text'), ok: t('memdbg.bulk.freeze') }))) return;
    const added = await add();
    if (!added) return;
    const ids = state.table.items.slice(-added).map((e) => e.id); // import appends
    if (!(await ui.table.each(ids, { frozen: true }, bar.step))) toast(t('memdbg.bulk.frozen', { n: ids.length }), 'ok');
  }
  async function release() {
    await ui.table.load();
    const ids = state.table.items.filter((e) => e.frozen && (sel.has(e.address) || (e.pointer && sel.has(e.pointer.base)))).map((e) => e.id);
    if (!ids.length) { toast(t('memdbg.bulk.unfreeze.none')); return; }
    await ui.table.each(ids, { frozen: false }, bar.step);
  }
  return () => [
    { value: 'add', icon: 'plus', label: t('memdbg.hit.add_sel'), run: add },
    type && { value: 'write', icon: 'brush', label: t('memdbg.bulk.write'), sub: t('memdbg.menu.value.sub'), run: write },
    { value: 'freeze', icon: 'lock', label: t('memdbg.bulk.freeze'), sub: t('memdbg.bulk.freeze.hits'), run: freeze },
    { value: 'release', icon: 'unlock', label: t('memdbg.bulk.unfreeze'), sub: t('memdbg.bulk.unfreeze.sub'), run: release },
  ];
}

// --- scan ---------------------------------------------------------------------------------------

function presetPick(value, range, onChange) {
  const options = Object.keys(PRESETS).map((k) => ({ value: k, label: t('memdbg.regions.' + k), sub: t('memdbg.regions.' + k + '.sub') }));
  options.push({ value: 'custom', label: range ? `${range.start}–${range.end}` : t('memdbg.regions.custom'), sub: t('memdbg.regions.custom.sub') });
  return pick({ label: t('memdbg.regions'), options, value, onChange });
}
const regionsOf = (preset, range) => (preset === 'custom' ? range : PRESETS[preset]);

async function askRange() {
  let out = null;
  const v = await promptSheet({ title: t('memdbg.regions.custom'), text: t('memdbg.regions.custom.text'), placeholder: '0x200000000-0x200200000', ok: t('common.continue'),
    validate: (s) => { const m = /^\s*(0x[0-9a-f]+)\s*[-–]\s*(0x[0-9a-f]+)\s*$/i.exec(s); out = m && BigInt(m[1]) < BigInt(m[2]) ? { start: m[1], end: m[2] } : null; return out ? '' : t('memdbg.regions.custom.bad'); } });
  return v === undefined ? null : out;
}

// --- desktop: the sidebar's memory range and protection, the job pill, the panel header ---------------

const presetFlags = (o) => (o.preset === 'flags' ? o.flags : PRESETS[o.preset] || {});
// The region filter the API takes: the preset or the boxes, cut to the start/end fields (go-to expressions allowed).
async function deskRegions(o) {
  const r = { ...presetFlags(o) };
  if (String(o.lo || '').trim()) r.start = hex(await evalExpr(o.lo));
  if (String(o.hi || '').trim()) r.end = hex(await evalExpr(o.hi));
  if (r.start && r.end && BigInt(r.start) >= BigInt(r.end)) throw new Error(t('memdbg.dk.range.bad'));
  return r;
}
// What a first scan looked at, for History: the preset or the boxes (W ✓ X ✗ ...), plus the range.
function regionsText(o) {
  const f = presetFlags(o), mark = (v) => (v === true ? '✓' : v === false ? '✗' : '–');
  const what = o.preset === 'flags' ? [['W', 'writable'], ['X', 'executable'], ['G', 'graphics'], ['S', 'system']].map(([k, n]) => k + ' ' + mark(f[n])).join(' ') : t('memdbg.regions.' + o.preset);
  return [what, o.lo || o.hi ? `${o.lo || '0x0'} – ${o.hi || '…'}` : ''].filter(Boolean).join(' · ');
}
// MEMORY RANGE and MEMORY PROTECTION bands; changing a box makes the preset "Custom".
function regionSecs(o, redraw, off) {
  const flags = presetFlags(o);
  const same = (a, b) => Object.keys({ ...a, ...b }).every((k) => a[k] === b[k]);
  const set = (k, v) => {
    const f = { ...flags };
    if (v === undefined) delete f[k]; else f[k] = v;
    o.flags = f;
    o.preset = Object.keys(PRESETS).find((p) => same(PRESETS[p], f)) || 'flags';
    redraw();
  };
  const options = Object.keys(PRESETS).map((k) => ({ value: k, label: t('memdbg.regions.' + k), sub: t('memdbg.regions.' + k + '.sub') }));
  if (o.preset === 'flags') options.push({ value: 'flags', label: t('memdbg.dk.custom') });
  const hints = { true: t('memdbg.dk.tri.on'), false: t('memdbg.dk.tri.off'), mixed: t('memdbg.dk.tri.any') };
  const box = (k, label) => triBox({ label, value: flags[k], disabled: off, hints, onChange: (v) => set(k, v) });
  return [
    sec(t('memdbg.dk.range'),
      field({ label: t('memdbg.dk.start'), value: o.lo, placeholder: t('memdbg.dk.nolimit'), disabled: off, oninput: (v) => { o.lo = v; } }),
      field({ label: t('memdbg.dk.end'), value: o.hi, placeholder: t('memdbg.dk.nolimit'), disabled: off, oninput: (v) => { o.hi = v; } })),
    sec(t('memdbg.dk.prot'),
      drop({ label: t('memdbg.dk.preset'), value: o.preset, options, disabled: off, onChange: (x) => { o.preset = x; redraw(); } }),
      h('div', { class: 'dk-cbs' }, box('writable', t('memdbg.dk.prot.w')), box('executable', t('memdbg.dk.prot.x')), box('graphics', t('memdbg.dk.prot.g')), box('system', t('memdbg.dk.prot.s'))),
      h('p', { class: 'dk-note muted', text: t('memdbg.dk.gfx.note') })),
  ];
}
// A table's header row (the same grid as its rows); cells: text or nodes.
const thead = (cells) => h('div', { class: 'fm-lh', role: 'row' }, cells.map((x) => (x instanceof Node ? x : h('span', { role: 'columnheader', text: x }))));

function scanPane() {
  const sc = state.scan, desk = state.desk;
  const form = h('div', { class: 'mdbg-form' }), hint = h('p', { class: 'hint', role: 'alert' }), bar = h('div', { class: 'mdbg-run' }), sum = h('div', { class: 'mdbg-sum' });
  const cnt = h('span', { class: 'dk-cnt' }), none = h('div', { class: 'dk-none' }), badge = h('span', { class: 'dk-bdg' }), ht = desk ? headTick(() => sb) : null;
  const hits = hitList({ label: t('memdbg.results'), fetch: (offset, limit) => call('GET', `/scan/results?session=${sid()}&offset=${offset}&limit=${limit}`),
    ...(desk ? { head: [ht, t('memdbg.dk.index'), t('memdbg.col.address'), t('memdbg.col.detail'), t('memdbg.col.value'), t('memdbg.col.previous'), ''], render: deskRow,
      keys: { ' ': (item) => toggle(item), Enter: (item, i, r) => r && editHit(item, r.querySelector('.vc')) },
      onDraw: (a, b, n) => { cnt.replaceChildren(...(n ? [h('b', { class: 'mono', text: `${fmtNum(a + 1)}–${fmtNum(b)}` }), ' ', t('memdbg.dk.of', { n: fmtNum(n) })] : [])); } }
      : { head: [t('memdbg.col.address'), t('memdbg.col.value'), t('memdbg.col.previous')], render: hitRow }) });
  const entryOf = (item) => ({ label: '', address: item.address, type: sc.type, length: isNum(sc.type) ? undefined : byteLength(sc.type, sc.value) || 16 });
  const sb = selBar({ sel: sc.sel, total: () => hits.count(), selectAll: () => selectHits('scan', sc.sel, hits.count()), redraw: drawSel,
    actions: () => hitActions({ sel: sc.sel, bar: sb, entryOf, type: sc.type })() });
  if (ht) sb.ticks.push(ht);

  // Desktop row: click puts the cursor on it (no write, no add), double-click adds it to the table, the value is edited in place.
  function deskRow(item, i) {
    const on = sc.sel.has(item.address), value = show(item.value, sc.type), moved = item.previous != null && value !== show(item.previous, sc.type), d = modOff(item.address);
    const vc = h('span', { class: 'vc' }, h('button', { class: 'v mono' + (moved ? ' chg' : '') + (item.value == null ? ' nul' : ''), type: 'button', text: value, title: value,
      'aria-label': t('memdbg.table.edit', { name: item.address }), onclick: (e) => { e.stopPropagation(); hits.focus(i); editHit(item, vc); } }));
    return h('div', { class: 'mdbg-hit fm-r', 'aria-selected': String(on), onclick: () => hits.focus(i), ondblclick: (e) => { if (!e.target.closest('button,input')) addHits([item]); },
      oncontextmenu: (e) => { e.preventDefault(); hits.focus(i); hitMenu(item, e); } },
      cbox(on, t('memdbg.hit.select', { address: item.address }), (e) => { e.stopPropagation(); toggle(item); }),
      h('span', { class: 'n', text: fmtNum(i + 1) }),
      h('span', { class: 'a mono', text: addrText(item.address) }),
      h('span', { class: 'd mono' + (d.mod ? ' mod' : ''), text: d.text, title: d.text }),
      vc,
      h('span', { class: 'p mono', text: show(item.previous, sc.type), title: show(item.previous, sc.type) }),
      h('button', { class: 'btn ghost icon sm mn', type: 'button', 'aria-label': t('memdbg.dk.more'), title: t('memdbg.dk.more'), 'aria-haspopup': 'menu',
        onclick: (e) => { e.stopPropagation(); hits.focus(i); hitMenu(item, e.currentTarget); } }, icon('dots')));
  }
  async function hitMenu(item, at) {
    const v = await choose(at, { title: item.address, text: modOff(item.address).text, items: [
      { value: 'add', icon: 'plus', label: t('memdbg.menu.add') },
      { value: 'freeze', icon: 'lock', label: t('memdbg.dk.addfreeze') },
      { value: 'edit', icon: 'brush', label: t('memdbg.menu.value'), sub: t('memdbg.menu.value.sub') },
      { value: 'mem', icon: 'ram', label: t('memdbg.menu.memory') },
      { value: 'ptr', icon: 'pointer', label: t('memdbg.menu.pointers'), sub: t('memdbg.menu.pointers.sub') },
      { value: 'paths', icon: 'link', label: t('memdbg.menu.paths'), sub: t('memdbg.menu.paths.sub') },
      { value: 'copy', icon: 'copy', label: t('memdbg.menu.copy'), sub: item.address },
      { value: 'detail', icon: 'copy', label: t('memdbg.dk.copydetail'), sub: modOff(item.address).text }] });
    try {
      if (v === 'add') await addHits([item]);
      else if (v === 'freeze') {
        const e = await call('POST', '/table', withSession(entryOf(item)));
        await call('PATCH', `/table/${e.id}`, withSession({ frozen: true }));
        toast(t('memdbg.bulk.frozen', { n: 1 }), 'ok');
        await ui.table.load();
      } else if (v === 'edit') { const c = hits.box.querySelector('.cur .vc'); if (c) editHit(item, c); }
      else if (v === 'mem') showInMemory(item.address);
      else if (v === 'ptr') ui.find.pointersTo(item.address);
      else if (v === 'paths') ui.find.pathsTo(item.address);
      else if (v === 'copy' || v === 'detail') { if (await copyText(v === 'copy' ? item.address : modOff(item.address).text)) toast(t('memdbg.copied'), 'ok'); }
    } catch (e) { toastErr(e); }
  }
  // The typed value is written once, on Enter; code or read-only memory asks first.
  function editHit(item, cell) {
    const type = sc.type;
    editCell(cell, { value: item.value == null ? '' : show(item.value, type), validate: (v) => checkValue(type, v), done: () => Promise.resolve(hits.refresh()).catch(toastErr),
      commit: async (v) => {
        const r = regionAt(BigInt(item.address));
        if ((!r || !r.protection.includes('w')) && !(await confirmSheet({ title: t('memdbg.write.code'), text: t('memdbg.write.code.text', { where: describe(BigInt(item.address)) }), ok: t('common.continue'), danger: true }))) return;
        await call('POST', '/write', withSession(type === 'bytes' ? { address: item.address, hex: v.trim() } : { address: item.address, type, value: wire(type, v) }));
        toast(t('memdbg.write.done', { value: wire(type, v), address: item.address }), 'ok');
      } });
  }

  function hitRow(item) {
    const on = sc.sel.has(item.address), value = show(item.value, sc.type), moved = item.previous != null && value !== show(item.previous, sc.type);
    return h('div', { class: 'mdbg-hit' + (on ? ' on' : '') },
      tickBox(on, t('memdbg.hit.select', { address: item.address }), () => toggle(item)),
      h('button', { class: 'm', type: 'button', 'aria-label': t('memdbg.hit.add', { address: item.address, value }), onclick: () => (sc.sel.size ? toggle(item) : addHits([item])) },
        // inside the executable or a library: "module+offset" under the address (it is the same after a restart)
        h('span', { class: 'a mono' }, item.address, item.module ? h('small', { text: item.module }) : null),
        h('span', { class: 'v mono' + (moved ? ' chg' : ''), text: value }), h('span', { class: 'p mono', text: show(item.previous, sc.type) })));
  }
  function toggle(item) {
    if (!sc.sel.delete(item.address)) sc.sel.set(item.address, item);
    drawSel();
  }
  function drawSel() {
    hits.draw();
    sb.draw();
  }
  // Adding to the table only saves the address: nothing is written to the game.
  async function addHits(items) {
    try {
      await call('POST', '/table', withSession(entryOf(items[0])));
      toast(t('memdbg.hit.added', { n: 1 }), 'ok');
    } catch (e) { toastErr(e); }
    ui.table.load().catch(toastErr);
  }

  function drawForm() {
    const numeric = isNum(sc.type), list = sc.has ? (numeric ? NEXT : RAW_NEXT) : numeric ? FIRST : ['exact'];
    if (!list.includes(sc.compare)) sc.compare = list[0];
    hint.textContent = '';
    if (desk) { clear(form, deskForm(list, numeric), hint); return; }
    clear(form,
      h('div', { class: 'mdbg-two' },
        pick({ label: t('memdbg.type'), value: sc.type, disabled: sc.has || sc.busy, options: TYPES.map((x) => ({ value: x, label: typeName(x) })), onChange: (x) => { sc.type = x; drawForm(); } }),
        pick({ label: t('memdbg.compare'), value: sc.compare, disabled: sc.busy, options: list.map((x) => ({ value: x, label: t('memdbg.compare.' + x) })), onChange: (x) => { sc.compare = x; drawForm(); } })),
      TAKES_VALUE.has(sc.compare) ? h('div', { class: 'mdbg-two' },
        field({ label: sc.compare === 'between' ? t('memdbg.value.from') : t('memdbg.value'), value: sc.value, placeholder: sc.type === 'bytes' ? 'DE AD BE EF' : '',
          oninput: (v) => { sc.value = v; }, onenter: () => run(!sc.has) }),
        sc.compare === 'between' ? field({ label: t('memdbg.value.to'), value: sc.value2, oninput: (v) => { sc.value2 = v; }, onenter: () => run(!sc.has) }) : null) : null,
      sc.has ? null : h('div', { class: 'mdbg-two' },
        presetPick(sc.preset, sc.range, async (x) => {
          if (x === 'custom') { const r = await askRange(); if (r) sc.range = r; else x = sc.range ? 'custom' : 'game'; }
          sc.preset = x;
          drawForm();
        }),
        numeric && SIZE[sc.type] > 1 ? pick({ label: t('memdbg.align'), value: sc.every ? 'one' : 'type', onChange: (x) => { sc.every = x === 'one'; },
          options: [{ value: 'type', label: t('memdbg.align.type'), sub: t('memdbg.align.type.sub') }, { value: 'one', label: t('memdbg.align.one'), sub: t('memdbg.align.one.sub') }] }) : null),
      hint);
  }

  // Desktop sidebar in DynaDbg's order. The range, boxes and settings only shape a first scan: locked after it.
  function deskForm(list, numeric) {
    const off = sc.has || sc.busy, between = sc.compare === 'between';
    const val = (k, label) => field({ label, value: sc[k], placeholder: sc.type === 'bytes' ? 'DE AD BE EF' : '', oninput: (v) => { sc[k] = v; }, onenter: () => run(!sc.has) });
    return [
      helpNote(t('memdbg.offline')),
      sec(t('memdbg.pane.scan'),
        drop({ label: t('memdbg.type'), value: sc.type, disabled: off, options: TYPES.map((x) => ({ value: x, label: typeName(x) })), onChange: (x) => { sc.type = x; drawForm(); } }),
        drop({ label: t('memdbg.dk.stype'), value: sc.compare, disabled: sc.busy, options: list.map((x) => ({ value: x, label: t('memdbg.compare.' + x) })), onChange: (x) => { sc.compare = x; drawForm(); } }),
        TAKES_VALUE.has(sc.compare) ? (between ? h('div', { class: 'fm-f2' }, val('value', t('memdbg.value.from')), val('value2', t('memdbg.value.to'))) : val('value', t('memdbg.value'))) : null),
      regionSecs(sc, drawForm, off),
      sec(t('memdbg.dk.settings'),
        drop({ label: t('memdbg.dk.align'), value: numeric ? sc.align : 1, disabled: off || !numeric, onChange: (x) => { sc.align = x; },
          options: ALIGN.map((n) => ({ value: n, label: n ? t('memdbg.dk.align.n', { n }) : t('memdbg.dk.align.type', { n: SIZE[sc.type] || 1 }) })) }),
        sc.type === 'f32' || sc.type === 'f64' ? field({ label: t('memdbg.dk.tol'), value: sc.tol, placeholder: t('memdbg.dk.tol.ph'), disabled: off, oninput: (v) => { sc.tol = v; }, onenter: () => run(!sc.has) }) : null),
    ];
  }

  function drawBar() {
    const s = sc.status || {};
    if (desk) {
      clear(bar, sc.busy ? runBar(s, () => call('POST', '/scan/cancel', withSession()).catch(toastErr))
        : !sc.has ? h('button', { class: 'btn primary block', type: 'button', onclick: () => run(true) }, icon('search'), t('memdbg.scan.first'))
          : [h('button', { class: 'btn primary block', type: 'button', onclick: () => run(false) }, icon('search'), t('memdbg.scan.next')),
            h('div', { class: 'fm-f2' },
              h('button', { class: 'btn tonal', type: 'button', disabled: !sc.undo, onclick: undo }, icon('back'), t('memdbg.scan.undo')),
              h('button', { class: 'btn tonal', type: 'button', onclick: reset }, icon('refresh'), t('memdbg.scan.new')))]);
      const n = sc.has && !sc.busy ? s.count || 0 : 0;
      clear(none, n ? null : sc.busy ? empty('search', t('memdbg.dk.running')) : sc.has ? empty('search', t('memdbg.hits.none')) : empty('search', t('memdbg.dk.noscan')));
      none.hidden = !!n;
      clear(badge, n && s.truncated ? cutBadge(s) : null);
      drawHist();
      if (ui.top) ui.top();
      return;
    }
    if (sc.busy) clear(bar, runBar(s, () => call('POST', '/scan/cancel', withSession()).catch(toastErr)));
    else if (!sc.has) clear(bar, h('button', { class: 'btn primary lg block', type: 'button', onclick: () => run(true) }, icon('search'), t('memdbg.scan.first')));
    else clear(bar, h('div', { class: 'mdbg-acts' },
      h('button', { class: 'btn primary', type: 'button', onclick: () => run(false) }, icon('search'), t('memdbg.scan.next')),
      h('button', { class: 'btn outline', type: 'button', disabled: !sc.undo, onclick: undo }, icon('back'), t('memdbg.scan.undo')),
      h('button', { class: 'btn outline', type: 'button', onclick: reset }, icon('refresh'), t('memdbg.scan.new'))));
    clear(sum, sc.has && !sc.busy ? [
      h('p', { class: 'n', role: 'status' }, h('b', { class: 'mono', text: fmtNum(s.count || 0) }), ' ', t('memdbg.hits', { n: s.count || 0 }),
        s.truncated ? cutBadge(s) : null),
      h('p', { class: 'muted', text: s.truncated && s.covered < 1 ? t('memdbg.covered.help') : s.count ? t('memdbg.hits.help') : t('memdbg.hits.none') })] : null);
  }

  function check() {
    if (!TAKES_VALUE.has(sc.compare)) return '';
    const type = sc.compare.endsWith('_by') && !isNum(sc.type) ? 'i32' : sc.type;
    return checkValue(type, sc.value) || (sc.compare === 'between' ? checkValue(type, sc.value2) : '');
  }

  async function run(first) {
    if (sc.busy) return;
    const err = check();
    hint.textContent = err;
    hint.classList.toggle('err', !!err);
    if (err) return;
    const body = withSession({ compare: sc.compare });
    if (TAKES_VALUE.has(sc.compare)) body.value = wire(sc.type, sc.value);
    if (sc.compare === 'between') body.value2 = wire(sc.type, sc.value2);
    if (first) {
      body.type = sc.type;
      body.alignment = isNum(sc.type) && !sc.every ? SIZE[sc.type] : 1;
      const regions = regionsOf(sc.preset, sc.range);
      if (regions && Object.keys(regions).length) body.regions = regions;
    }
    if (first && desk) {
      delete body.alignment; // the server's default: the type's own size, 1 for bytes and text
      if (isNum(sc.type) && sc.align) body.alignment = sc.align;
      try {
        const regions = await deskRegions(sc);
        if (Object.keys(regions).length) body.regions = regions; else delete body.regions;
        const tol = String(sc.tol).trim();
        if ((sc.type === 'f32' || sc.type === 'f64') && tol) {
          if (!(Number(tol) >= 0)) throw new Error(t('memdbg.value.float'));
          body.tolerance = Number(tol);
        }
      } catch (e) { hint.textContent = e.message; hint.classList.add('err'); return; }
    }
    try {
      await call('POST', first ? '/scan/first' : '/scan/next', body);
      // History (desktop): one row when this scan finishes
      sc.pending = { step: first ? 'first' : 'next', type: sc.type, compare: sc.compare, where: first && desk ? regionsText(sc) : '',
        value: TAKES_VALUE.has(sc.compare) ? (sc.compare === 'between' ? `${sc.value} – ${sc.value2}` : sc.value) : '' };
      sc.busy = true;
      sc.status = { state: 'running', progress: 0, count: 0 };
      sc.sel.clear(); // the rows of the set being narrowed are not results of this scan
      hits.reset(0);
      sb.draw();
      drawForm();
      drawBar();
      follow('scan', (s, e) => settle(s, e, !first));
    } catch (e) { toastErr(e); }
  }

  function settle(s, err, wasNext) {
    if (err) { sc.busy = false; toastErr(err); drawBar(); return; }
    sc.status = s;
    if (s.type && TYPES.includes(s.type)) sc.type = s.type;
    if (s.state === 'running') { if (!sc.busy) { sc.busy = true; drawForm(); } drawBar(); return; } // a scan found running on opening: lock its form
    sc.busy = false;
    if (sc.pending && s.state === 'done') sc.hist.push({ ...sc.pending, count: s.count || 0, truncated: s.truncated, ms: s.elapsedMs || 0, at: new Date() });
    sc.pending = null;
    sc.has = s.state === 'done' || ((s.state === 'cancelled' || s.state === 'failed') && s.count > 0);
    if (s.state === 'done' && wasNext !== undefined) sc.undo = wasNext;
    if (s.state === 'failed') toast(s.error || t('memdbg.scan.failed'), 'err', 4200);
    if (s.state === 'cancelled') toast(t('memdbg.scan.cancelled'));
    sc.sel.clear();
    drawForm();
    drawBar();
    hits.reset(sc.has ? s.count : 0);
    sb.draw();
  }

  async function undo() {
    try {
      await call('POST', '/scan/undo', withSession());
      sc.undo = false;
      const s = await call('GET', `/scan/status?session=${sid()}`);
      sc.hist.push({ step: 'undo', type: sc.type, count: s.count || 0, truncated: s.truncated, at: new Date() });
      settle(s);
    } catch (e) { toastErr(e); }
  }
  async function reset() {
    try {
      await call('POST', '/scan/reset', withSession());
      Object.assign(sc, { has: false, undo: false, status: null, hist: [] });
      sc.sel.clear();
      drawForm();
      drawBar();
      hits.reset(0);
      sb.draw();
    } catch (e) { toastErr(e); }
  }

  // History (desktop): this session's finished steps, newest first; nothing of it is kept on the server.
  const hist = h('div', { class: 'scr dk-hist', role: 'table', 'aria-label': t('memdbg.dk.history') });
  function drawHist() {
    if (!desk) return;
    tabs.count('hist', sc.hist.length);
    histUndo.disabled = !sc.undo || sc.busy;
    if (!sc.hist.length) { clear(hist, h('div', { class: 'dk-none' }, empty('clock', t('memdbg.dk.history.empty')))); return; }
    const at = (d) => d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit', hour12: false });
    clear(hist, thead([t('memdbg.dk.index'), t('memdbg.dk.step'), t('memdbg.type'), t('memdbg.compare'), t('memdbg.value'), t('memdbg.mem.regions'), t('memdbg.results'), t('memdbg.dk.took'), t('memdbg.dk.at')]),
      h('div', { class: 'fm-list rows' }, sc.hist.map((x, i) => [i + 1, x]).reverse().map(([n, x], i) => h('div', { class: 'fm-r' + (i ? '' : ' now'), role: 'row' },
        [h('span', { class: 'n', text: String(n) }), h('span', { class: 'st', text: t('memdbg.scan.' + x.step) }), h('span', { text: x.type ? shortType(x.type) : '—' }),
          h('span', { text: x.compare ? t('memdbg.compare.' + x.compare) : '—' }), h('span', { class: 'mono', text: x.value || '—' }), h('span', { text: x.where || '—' }),
          h('span', { class: 'mono e' }, fmtNum(x.count), x.truncated ? h('span', { class: 'badge warn', text: t('memdbg.truncated') }) : null),
          h('span', { class: 'mono e mu', text: x.ms != null ? (x.ms / 1000).toFixed(2) + ' s' : '—' }), h('span', { class: 'mono e mu', text: at(x.at) })].map((c) => { c.setAttribute('role', 'cell'); return c; })))));
  }

  // Desktop main: Results, Bookmarks (the address table, moved in by placeTable) and History.
  const tabs = desk ? deskTabs([{ id: 'res', label: t('memdbg.results'), icon: 'bars' }, { id: 'table', label: t('memdbg.dk.bookmarks'), icon: 'tag' }, { id: 'hist', label: t('memdbg.dk.history'), icon: 'clock' }],
    sc.tab, (id) => setTab(id)) : null;
  const histUndo = h('button', { class: 'btn tonal sm', type: 'button', onclick: undo }, icon('back'), t('memdbg.dk.undolast'));
  const views = desk ? {
    res: h('div', { class: 'dk-view' }, h('div', { class: 'fm-tools' }, sb.el, h('div', { class: 'grp end' }, badge, cnt)), hits.el, none),
    table: h('div', { class: 'dk-view' }),
    hist: h('div', { class: 'dk-view' }, h('div', { class: 'fm-tools' }, h('div', { class: 'grp end' }, histUndo)), hist),
  } : null;
  function setTab(id) {
    sc.tab = id;
    tabs.set(id);
    for (const [k, v] of Object.entries(views)) v.hidden = k !== id;
    views[id].querySelector('.fm-tools').prepend(tabs);
    if (id === 'res') hits.show();
    if (id === 'table' && state.session) ui.table.load().catch(toastErr);
  }

  const el = desk ? h('div', { class: 'mdbg-pane p-scan dk-split' }, h('aside', { class: 'fm-side' }, h('div', { class: 'fm-drives' }, form), bar), h('div', { class: 'dk-mainp' }, ...Object.values(views)))
    : h('div', { class: 'mdbg-pane p-scan' }, sectionLabel(t('memdbg.pane.scan')), h('div', { class: 'mdbg-card' }, form, bar), sum, sb.el, hits.el);
  return {
    el, hits, setTab, form: drawForm, tableHost: views && views.table, count: (id, n) => tabs && tabs.count(id, n),
    restore: () => { drawForm(); drawBar(); hits.reset(0); if (desk) setTab(sc.tab); follow('scan', (s, e) => (e ? null : settle(s))); },
  };
}

// Desktop tab bar: role=tablist, arrow keys move between tabs; count(id, n) puts a badge on a tab.
function deskTabs(items, value, onChange) {
  const el = h('div', { class: 'seg fm-vseg', role: 'tablist' }, items.map((it) => h('button', { type: 'button', role: 'tab', 'data-t': it.id, 'aria-selected': String(it.id === value), tabindex: it.id === value ? '0' : '-1',
    onclick: () => onChange(it.id) }, icon(it.icon), h('span', { text: it.label }), h('span', { class: 'cn', hidden: true }))));
  el.addEventListener('keydown', (e) => {
    const all = [...el.children], i = all.indexOf(document.activeElement), d = { ArrowRight: 1, ArrowLeft: -1 }[e.key] * (document.dir === 'rtl' ? -1 : 1);
    if (i < 0 || !d) return;
    e.preventDefault();
    const b = all[(i + d + all.length) % all.length];
    b.focus();
    onChange(b.dataset.t);
  });
  el.set = (id) => { for (const b of el.children) { b.setAttribute('aria-selected', String(b.dataset.t === id)); b.tabIndex = b.dataset.t === id ? 0 : -1; } };
  el.count = (id, n) => { const b = el.querySelector(`[data-t="${id}"] .cn`); if (b) { b.hidden = !n; b.textContent = fmtNum(n); } };
  return el;
}

// --- address table ------------------------------------------------------------------------------

const offNum = (o) => (String(o)[0] === '-' ? -Number(String(o).slice(1)) : Number(o));
const offText = (o) => (offNum(o) < 0 ? '-' + hex(-offNum(o)) : hex(offNum(o)));
const pathBase = (p) => (p.module ? `${p.module}+${p.base}` : p.base); // with a module the base counts from where it starts
const pathText = (p) => p.offsets.reduce((s, o) => `[${s}]${offNum(o) < 0 ? '' : '+'}${offText(o)}`, pathBase(p));
const entryName = (e) => e.label || e.address || t('memdbg.table.broken');

function tablePane() {
  const tb = state.table, desk = state.desk;
  const list = h('div', { class: desk ? 'fm-list rows' : 'list mdbg-tl', role: desk ? 'rowgroup' : null });
  const ht = desk ? headTick(() => sb) : null;
  const sb = selBar({ sel: tb.sel, total: () => tb.items.length, selectAll: () => { for (const e of tb.items) tb.sel.add(e.id); }, redraw: () => paint(),
    actions: () => [
      { value: 'write', icon: 'brush', label: t('memdbg.bulk.write'), sub: t('memdbg.menu.value.sub'), run: bulkWrite },
      { value: 'freeze', icon: 'lock', label: t('memdbg.bulk.freeze'), run: bulkFreeze },
      { value: 'release', icon: 'unlock', label: t('memdbg.bulk.unfreeze'), run: () => each(tb.items.filter((e) => tb.sel.has(e.id) && e.frozen).map((e) => e.id), { frozen: false }, sb.step) },
      { value: 'remove', icon: 'trash', label: t('memdbg.bulk.remove'), danger: true, run: bulkRemove }] });
  if (ht) sb.ticks.push(ht);
  const file = h('input', { type: 'file', accept: '.json,application/json', hidden: true, 'aria-hidden': 'true', onchange: () => { const f = file.files[0]; file.value = ''; if (f) importFile(f); } });
  const find = (id) => tb.items.find((e) => e.id === id);
  const patch = (id, body) => call('PATCH', `/table/${id}`, withSession(body));
  // A table can hold 1024 entries: only the first ROWS are drawn, the next ones when the end of the list scrolls into view
  // (rows differ in height, so they are added, not swapped as in the results list).
  const ROWS = 60, more = h('div', { class: 'mdbg-more', 'aria-hidden': 'true' });
  let shown = ROWS;
  // 600px early, so the rows are there before the end is reached
  const grow = new IntersectionObserver((es) => { if (es.some((x) => x.isIntersecting) && shown < tb.items.length) { shown += ROWS; paint(); } }, { rootMargin: '600px' });

  async function load() {
    if (!state.session) return;
    tb.items = await call('GET', `/table?session=${sid()}`);
    for (const id of tb.sel) if (!find(id)) tb.sel.delete(id);
    paint();
  }

  function paint() {
    const n = frozen().length;
    if (ui.top) ui.top(); // desktop: the status bar counts the frozen values
    else {
      ui.frz.hidden = !n;
      if (n) clear(ui.frz, icon('lock'), h('span', { text: t('memdbg.frozen.bar', { n }) }),
        h('button', { class: 'btn outline sm', type: 'button', onclick: () => each(frozen().map((e) => e.id), { frozen: false }) }, t('memdbg.frozen.stop_all')));
      ui.seg.querySelector('[data-s=table] span').textContent = tb.items.length ? t('memdbg.pane.table.n', { n: tb.items.length }) : t('memdbg.pane.table');
    }
    if (desk) ui.scan.count('table', tb.items.length);
    if (desk && list.querySelector('input')) { sb.draw(); return; } // a value or name is being typed in place
    if (tb.items.length <= ROWS) shown = ROWS;
    const rows = tb.items.slice(0, shown);
    const sig = rows.map((e) => [e.id, e.label, e.type, e.address, e.frozen, e.freezeMode, e.frozenValue, tb.sel.has(e.id)].join('|')).join('\n');
    if (list.dataset.sig === sig) {
      for (const e of rows) {
        const v = list.querySelector(`[data-v="${e.id}"]`), sw = list.querySelector(`[data-f="${e.id}"]`);
        if (v.textContent !== show(e.value, e.type)) { v.textContent = show(e.value, e.type); v.classList.remove('chg'); void v.offsetWidth; v.classList.add('chg'); }
        if (!tb.busy.has(e.id)) setSwitch(sw, e.frozen);
      }
    } else {
      list.dataset.sig = sig;
      clear(list, tb.items.length ? [rows.map(desk ? deskEntry : entryRow), tb.items.length > shown ? more : null] : desk ? h('div', { class: 'dk-none' }, empty('scroll', t('memdbg.table.empty'), t('memdbg.table.empty.text')))
        : empty('scroll', t('memdbg.table.empty'), t('memdbg.table.empty.text')));
      // observed anew each time it is put back: that reports where it is now, also when it never left the view
      grow.unobserve(more);
      if (tb.items.length > shown) grow.observe(more);
    }
    sb.draw();
  }

  // Desktop row: freeze toggle, label (double-click renames in place), address, detail, type, value (click edits in place),
  // freeze mode while frozen, menu. Arrow keys move between rows, Space selects, Enter edits the value.
  function deskEntry(e) {
    const name = entryName(e), on = tb.sel.has(e.id), toggle = () => { if (!tb.sel.delete(e.id)) tb.sel.add(e.id); paint(); };
    const d = e.address ? modOff(e.address) : null;
    const where = e.pointer ? [icon('link'), h('span', { text: e.pointer.offsets.reduce((x, o) => `[${x}] ${offNum(o) < 0 ? '-' : '+'} ${hex(Math.abs(offNum(o)))}`,
      e.pointer.module ? `${e.pointer.module} + ${e.pointer.base}` : modOff(e.pointer.base).mod ? modOff(e.pointer.base).text : e.pointer.base) })]
      : d ? d.text : '—';
    const fz = switchEl(e.frozen, (next, b) => freeze(e.id, next, b), t('memdbg.freeze.label', { name }));
    fz.dataset.f = e.id;
    const lc = h('span', { class: 'lb' + (e.label ? '' : ' mu'), text: e.label || t('memdbg.dk.nolabel'), ondblclick: () => rename(e, lc) });
    const vc = h('span', { class: 'vc' }, h('button', { class: 'v mono', type: 'button', 'data-v': e.id, title: show(e.value, e.type), 'aria-label': t('memdbg.table.edit', { name }), onclick: (ev) => { ev.stopPropagation(); editEntry(e, vc); } }, show(e.value, e.type)));
    const r = h('div', { class: 'fm-r' + (e.frozen ? ' frz' : ''), 'aria-selected': String(on), role: 'row', tabindex: '0', 'data-id': e.id,
      oncontextmenu: (ev) => { ev.preventDefault(); entryMenu(e.id, ev); },
      onkeydown: (ev) => {
        if (ev.target !== r) return;
        if (ev.key === ' ') { ev.preventDefault(); toggle(); list.querySelector(`[data-id="${e.id}"]`)?.focus(); }
        else if (ev.key === 'Enter') { ev.preventDefault(); editEntry(e, vc); }
        else if (ev.key === 'ArrowDown' || ev.key === 'ArrowUp') { ev.preventDefault(); (ev.key === 'ArrowDown' ? r.nextElementSibling : r.previousElementSibling)?.focus(); }
      } },
      cbox(on, t('memdbg.table.select', { name }), (ev) => { ev.stopPropagation(); toggle(); }), fz, lc,
      h('span', { class: e.address ? 'a mono' : 'a bad', text: e.address ? addrText(e.address) : t('memdbg.table.broken') }),
      h('span', { class: 'd mono' + (e.pointer || (d && d.mod) ? ' mod' : '') }, where),
      h('span', { class: 'ty', text: isNum(e.type) ? shortType(e.type) : `${shortType(e.type)} · ${e.length || 16}` }),
      vc,
      h('span', { class: 'md' }, e.frozen && isNum(e.type) ? drop({ label: t('memdbg.menu.mode'), bare: true, value: e.freezeMode || 'exact', onChange: (x) => patch(e.id, { freezeMode: x }).then(load).catch(toastErr),
        options: FREEZE.map((x) => ({ value: x, label: t('memdbg.dk.fz.' + x), sub: t('memdbg.freeze.' + x + '.sub') })) }) : null),
      h('button', { class: 'btn ghost icon sm mn', type: 'button', 'aria-label': t('memdbg.dk.more'), title: t('memdbg.dk.more'), 'aria-haspopup': 'menu', onclick: (ev) => { ev.stopPropagation(); entryMenu(e.id, ev.currentTarget); } }, icon('dots')));
    return r;
  }
  function editEntry(e, cell) {
    editCell(cell, { value: e.value == null ? '' : show(e.value, e.type), validate: (v) => checkValue(e.type, v), done: () => load().catch(toastErr),
      commit: async (v) => { await patch(e.id, { value: wire(e.type, v) }); toast(t('memdbg.write.done', { value: wire(e.type, v), address: e.address || '' }), 'ok'); } });
  }
  function rename(e, cell) {
    editCell(cell, { value: e.label, validate: (v) => (new TextEncoder().encode(v).length > 128 ? t('memdbg.dk.label.long') : ''), done: () => load().catch(toastErr),
      commit: (v) => patch(e.id, { label: v.trim() }) });
  }

  function entryRow(e) {
    const name = entryName(e);
    const where = e.pointer ? pathText(e.pointer) + ' = ' + (e.address || t('memdbg.table.broken')) : e.module ? `${e.address} · ${e.module}` : e.address;
    const val = h('button', { class: 'mdbg-val mono', type: 'button', 'data-v': e.id, 'aria-label': t('memdbg.table.edit', { name }), onclick: () => editValue(e.id) }, show(e.value, e.type));
    const sw = switchEl(e.frozen, (next, b) => freeze(e.id, next, b), t('memdbg.freeze.label', { name }));
    sw.dataset.f = e.id;
    const toggle = () => { if (!tb.sel.delete(e.id)) tb.sel.add(e.id); paint(); };
    return row({ lead: tickBox(tb.sel.has(e.id), t('memdbg.table.select', { name }), toggle), t: name, s: `${typeName(e.type)} · ${where}`,
      d: e.frozen ? t('memdbg.freeze.' + (e.freezeMode || 'exact') + '.at', { value: show(e.frozenValue ?? e.value, e.type) }) : null,
      end: [e.frozen ? icon('lock', 'i fz') : null, val, sw], cls: 'mdbg-te' + (e.frozen ? ' frz' : ''), tap: () => (tb.sel.size ? toggle() : entryMenu(e.id)) });
  }

  // The one place a value is typed for a table entry. Writes once, on the user's OK.
  async function editValue(id) {
    const e = find(id);
    if (!e) return;
    const v = await promptSheet({ title: t('memdbg.write.title', { name: entryName(e) }), text: t('memdbg.write.text', { type: typeName(e.type), address: e.address || '?' }),
      value: e.value == null ? '' : show(e.value, e.type), ok: t('memdbg.write.ok'), validate: (s) => checkValue(e.type, s) });
    if (v === undefined) return;
    try {
      await patch(id, { value: wire(e.type, v) });
      toast(t('memdbg.write.done', { value: wire(e.type, v), address: e.address || '' }), 'ok');
    } catch (err) { toastErr(err); }
    load().catch(toastErr);
  }

  async function freeze(id, next, sw) {
    tb.busy.add(id);
    if (sw) setSwitch(sw, next);
    try { await patch(id, { frozen: next }); } catch (err) { if (sw) setSwitch(sw, !next); toastErr(err); }
    tb.busy.delete(id);
    load().catch(toastErr);
  }

  // at: the desktop row's menu button or right-click (a popup menu); a phone gets the action sheet.
  async function entryMenu(id, at) {
    const e = find(id);
    if (!e) return;
    const numeric = isNum(e.type);
    const v = await choose(at, { title: entryName(e), text: `${typeName(e.type)} · ${e.address || t('memdbg.table.broken')}`, items: [
      { value: 'value', icon: 'brush', label: t('memdbg.menu.value'), sub: t('memdbg.menu.value.sub') },
      { value: 'rename', icon: 'tag', label: t('memdbg.menu.rename') },
      { value: 'type', icon: 'swatch', label: t('memdbg.menu.type'), sub: typeName(e.type) },
      numeric && e.freezeMode && { value: 'mode', icon: 'lock', label: t('memdbg.menu.mode'), sub: t('memdbg.freeze.' + (e.freezeMode || 'exact')) },
      e.address && { value: 'mem', icon: 'ram', label: t('memdbg.menu.memory') },
      e.address && { value: 'ptr', icon: 'pointer', label: t('memdbg.menu.pointers'), sub: t('memdbg.menu.pointers.sub') },
      e.address && !e.pointer && { value: 'paths', icon: 'link', label: t('memdbg.menu.paths'), sub: t('memdbg.menu.paths.sub') },
      e.address && { value: 'copy', icon: 'copy', label: t('memdbg.menu.copy'), sub: e.address },
      desk && e.address && { value: 'detail', icon: 'copy', label: t('memdbg.dk.copydetail'), sub: modOff(e.address).text },
      { value: 'remove', icon: 'trash', label: t('common.remove'), danger: true }] });
    try {
      if (v === 'value' && desk) { const c = list.querySelector(`[data-v="${id}"]`); if (c) return editEntry(e, c.parentElement); }
      if (v === 'detail') { if (await copyText(modOff(e.address).text)) toast(t('memdbg.copied'), 'ok'); return; }
      if (v === 'value') return await editValue(id);
      if (v === 'rename') {
        const label = await promptSheet({ title: t('memdbg.menu.rename'), value: e.label, max: 128 });
        if (label !== undefined) await patch(id, { label });
      } else if (v === 'type') {
        const type = await chooseSheet({ title: t('memdbg.menu.type'), value: e.type, options: TYPES.map((x) => ({ value: x, label: typeName(x) })) });
        if (type && type !== e.type) await patch(id, { type });
      } else if (v === 'mode') {
        const freezeMode = await chooseSheet({ title: t('memdbg.menu.mode'), value: e.freezeMode || 'exact', options: FREEZE.map((x) => ({ value: x, label: t('memdbg.freeze.' + x), sub: t('memdbg.freeze.' + x + '.sub') })) });
        if (freezeMode) await patch(id, { freezeMode });
      } else if (v === 'mem') return showInMemory(e.address);
      else if (v === 'ptr') return ui.find.pointersTo(e.address);
      else if (v === 'paths') return ui.find.pathsTo(e.address);
      else if (v === 'copy') { if (await copyText(e.address)) toast(t('memdbg.copied'), 'ok'); }
      else if (v === 'remove') await call('DELETE', `/table/${id}?session=${sid()}`);
    } catch (err) { toastErr(err); }
    load().catch(toastErr);
  }

  // One PATCH after another: the console is busy running the game. step(i, n) shows how far it got.
  async function each(ids, body, step) {
    let failed = 0;
    for (const [i, id] of ids.entries()) {
      if (step) step(i + 1, ids.length);
      await patch(id, typeof body === 'function' ? body(find(id)) : body).catch(() => { failed++; });
    }
    if (failed) toast(t('memdbg.bulk.failed', { n: failed }), 'err');
    await load().catch(toastErr);
    return failed;
  }

  async function bulkWrite() {
    const picked = tb.items.filter((e) => tb.sel.has(e.id));
    const v = await promptSheet({ title: t('memdbg.bulk.write.title', { n: picked.length }), ok: t('common.continue'),
      validate: (s) => { const bad = picked.find((e) => checkValue(e.type, s)); return bad ? `${entryName(bad)}: ${checkValue(bad.type, s)}` : ''; } });
    if (v === undefined) return;
    const ok = await confirmSheet({ title: t('memdbg.bulk.confirm', { n: picked.length, value: v }), text: t('memdbg.bulk.confirm.text'), ok: t('memdbg.write.ok'), danger: true,
      body: h('div', { class: 'list' }, picked.slice(0, 6).map((e) => row({ t: entryName(e), s: `${typeName(e.type)} · ${e.address || '?'}`, end: h('span', { class: 'v mono', text: `${show(e.value, e.type)} → ${v}` }) })),
        picked.length > 6 ? row({ t: t('memdbg.bulk.more', { n: picked.length - 6 }), cls: 'info' }) : null) });
    if (!ok) return;
    const failed = await each(picked.map((e) => e.id), (e) => ({ value: wire(e.type, v) }), sb.step);
    if (!failed) toast(t('memdbg.bulk.done', { n: picked.length }), 'ok');
  }
  async function bulkFreeze() {
    const ids = [...tb.sel];
    if (await confirmSheet({ title: t('memdbg.bulk.freeze.title', { n: ids.length }), text: t('memdbg.bulk.freeze.text'), ok: t('memdbg.bulk.freeze') })) await each(ids, { frozen: true }, sb.step);
  }
  async function bulkRemove() {
    const ids = [...tb.sel];
    if (!(await confirmSheet({ title: t('memdbg.bulk.remove.title', { n: ids.length }), ok: t('common.remove'), danger: true }))) return;
    for (const [i, id] of ids.entries()) { sb.step(i + 1, ids.length); await call('DELETE', `/table/${id}?session=${sid()}`).catch(toastErr); }
    tb.sel.clear();
    load().catch(toastErr);
  }

  // Address by hand or a pointer path. given: {address, type, length, label, pointer}.
  async function add(given = {}) {
    let type = given.type || state.scan.type;
    const vals = { label: given.label || '', address: given.pointer ? pathBase(given.pointer) : given.address || '', offsets: given.pointer ? given.pointer.offsets.map(offText).join(', ') : '' };
    const hint = h('p', { class: 'hint', role: 'alert' });
    const body = h('div', { class: 'mdbg-form' },
      field({ label: t('memdbg.add.label'), value: vals.label, oninput: (v) => { vals.label = v; } }),
      field({ label: t('memdbg.add.address'), value: vals.address, placeholder: 'eboot+0x1a2b0', oninput: (v) => { vals.address = v; } }),
      field({ label: t('memdbg.add.offsets'), value: vals.offsets, placeholder: '0x18, 0x10', oninput: (v) => { vals.offsets = v; } }),
      pick({ label: t('memdbg.type'), value: type, options: TYPES.map((x) => ({ value: x, label: typeName(x) })), onChange: (x) => { type = x; } }),
      h('p', { class: 'hint', text: t('memdbg.add.help') }), h('p', { class: 'hint', text: t('memdbg.add.module') }), hint);
    await openSheet({ title: t('memdbg.add.title'), body, actions: [
      { label: t('memdbg.add.ok'), cls: 'primary', onclick: async (close) => {
        try {
          const base = hex(await evalExpr(vals.address));
          const offs = vals.offsets.split(/[\s,]+/).filter(Boolean);
          if (offs.some((o) => !/^-?(0x[0-9a-f]+|\d+)$/i.test(o)) || offs.length > 16) throw new Error(t('memdbg.add.offsets.bad'));
          const entry = { label: vals.label.trim(), type, length: isNum(type) ? undefined : given.length || 16 };
          // "module+offset" is kept as that, with or without offsets: the entry is right again after the game restarts
          const rel = modulePart(vals.address);
          if (rel) entry.pointer = { ...rel, offsets: offs.map(offNum) };
          else if (offs.length) entry.pointer = { base, offsets: offs.map(offNum) };
          else entry.address = base;
          await call('POST', '/table', withSession(entry));
          close(true);
          toast(t('memdbg.hit.added', { n: 1 }), 'ok');
          load().catch(toastErr);
        } catch (e) { hint.textContent = e.message; hint.classList.add('err'); }
      } },
      { label: t('common.cancel'), value: false }] });
  }

  // Import adds to the table and never freezes or writes (the file carries no frozen state).
  async function importFile(f) {
    try {
      const doc = JSON.parse(await f.text());
      const d = await call('POST', '/table/import', { ...doc, session: state.session });
      toast(t('memdbg.import.done', { n: d.imported }), 'ok');
    } catch (e) { toast(e instanceof SyntaxError ? t('memdbg.import.bad') : e.message, 'err', 4200); }
    load().catch(toastErr);
  }
  async function exportFile() {
    try {
      const doc = await call('GET', `/table/export?session=${sid()}`);
      const a = h('a', { href: URL.createObjectURL(new Blob([JSON.stringify(doc, null, 2)], { type: 'application/json' })), download: `memdbg-${state.proc.titleId || state.proc.pid}.json` });
      a.click();
      setTimeout(() => URL.revokeObjectURL(a.href), 1000);
    } catch (e) { toastErr(e); }
  }

  if (desk) {
    // Desktop: Scanner's Bookmarks tab (placeTable moves body there); el stays empty in the panes.
    const body = h('div', { class: 'dk-view' },
      h('div', { class: 'fm-tools' }, sb.el,
        h('div', { class: 'grp end' },
          h('button', { class: 'btn primary sm', type: 'button', onclick: () => add() }, icon('plus'), t('memdbg.dk.addaddr')),
          h('button', { class: 'btn tonal sm', type: 'button', onclick: () => file.click() }, icon('upload'), t('memdbg.import')),
          h('button', { class: 'btn tonal sm', type: 'button', onclick: exportFile }, icon('download'), t('memdbg.export')))),
      h('div', { class: 'scr dk-entries', role: 'table', 'aria-label': t('memdbg.dk.table.t') },
        thead([ht, '', t('memdbg.add.label'), t('memdbg.col.address'), t('memdbg.col.detail'), t('memdbg.dk.type'), t('memdbg.col.value'), t('memdbg.dk.fzmode'), '']), list), file);
    return { el: h('div', { class: 'mdbg-pane p-table' }), body, list, load, add, each };
  }
  const el = h('div', { class: 'mdbg-pane p-table' }, sectionLabel(t('memdbg.pane.table')),
    h('div', { class: 'mdbg-acts mdbg-tacts' },
      h('button', { class: 'btn tonal sm', type: 'button', onclick: () => add() }, icon('plus'), t('memdbg.add.title')),
      h('button', { class: 'btn outline sm', type: 'button', onclick: () => file.click() }, icon('upload'), t('memdbg.import')),
      h('button', { class: 'btn outline sm', type: 'button', onclick: exportFile }, icon('download'), t('memdbg.export'))),
    file, sb.el, list, helpNote(t('memdbg.table.help')));
  return { el, list, load, add, each };
}

// --- memory viewer ------------------------------------------------------------------------------

function showInMemory(address) {
  setPane('mem');
  ui.mem.open(BigInt(address)).catch(toastErr);
}

function memPane() {
  const vw = state.view, desk = state.desk;
  const grid = h('div', { class: 'mdbg-hex', role: 'group', 'aria-label': t('memdbg.mem.bytes'), tabindex: desk ? '0' : null, title: desk ? t('memdbg.dk.hint.mem') : null }), where = h('p', { class: desk ? 'fm-pv-sub' : 'mdbg-where mono', role: 'status' });
  const insp = h(desk ? 'dl' : 'div', { class: desk ? 'fm-kv' : 'list kv' }), hint = h('p', { class: 'hint', role: 'alert' });
  const selName = h('p', { class: 'fm-pv-name mono' }); // desktop: the inspector's title, the selected byte's address
  let cells = [], lines = [], built = '', expr = '', start, shown; // start: the empty state, shown: the bytes
  const size = () => vw.cols * vw.rows;
  const input = field({ label: t('memdbg.mem.goto'), bare: desk, value: '', placeholder: desk ? '0x200000000, eboot.bin+0x1000, [base]+8' : 'eboot+0x20', oninput: (v) => { expr = v; }, onenter: jump });

  async function jump() {
    hint.textContent = '';
    try { await open(await evalExpr(expr)); } catch (e) { hint.textContent = e.message; hint.classList.add('err'); }
  }
  async function open(address) {
    start.hidden = true;
    shown.hidden = false;
    vw.cols = desk || matchMedia('(min-width:760px)').matches ? 16 : 8;
    // desktop: as many rows as the panel holds (at least VIEW_ROWS); the header row and padding take 2.75rem
    if (desk) vw.rows = Math.max(VIEW_ROWS, Math.floor((hexp.clientHeight / parseFloat(getComputedStyle(document.documentElement).fontSize) - 2.75) / 1.5));
    vw.sel = address;
    vw.base = address - (address % BigInt(vw.cols));
    await refresh(true);
    await inspect();
  }
  async function page(dir) {
    const next = vw.base + BigInt(dir * size());
    if (next < 0n) return;
    vw.base = next;
    vw.sel = next;
    await refresh(true);
    await inspect();
  }

  // One request per tick: what changed in the window (and, when the backend sends them, the bytes).
  async function refresh(fresh) {
    const d = await call('GET', `/view/changes?session=${sid()}&address=${hex(vw.base)}&size=${size()}`);
    const changed = d.first || fresh ? [] : d.changed || [];
    let win = d;
    if (!d.hex && (fresh || changed.length || !vw.bytes)) win = await call('POST', '/read', withSession({ address: hex(vw.base), size: size() }));
    if (win.hex) {
      vw.bytes = bytesOf(win.hex);
      vw.ok = new Uint8Array(size());
      for (const [o, n] of win.readable || [[0, size()]]) vw.ok.fill(1, o, o + n);
    }
    paint(new Set(changed.flatMap(([o, n]) => Array.from({ length: n }, (_, k) => o + k))));
    return changed.length;
  }

  function paint(changed) {
    const key = hex(vw.base) + '/' + vw.cols + '/' + vw.rows;
    if (built !== key) {
      built = key;
      cells = [];
      lines = [];
      clear(grid, desk ? h('div', { class: 'ln hd', 'aria-hidden': 'true' }, h('span', { class: 'a', text: t('memdbg.col.address') }),
        h('span', { class: 'hx' }, Array.from({ length: vw.cols }, (_, c) => h('span', { class: 'b mono', text: c.toString(16).padStart(2, '0').toUpperCase() }))), h('span', { class: 'tx', text: 'ASCII' })) : null,
      Array.from({ length: vw.rows }, (_, r) => {
        const tx = h('span', { class: 'tx mono', 'aria-hidden': 'true' });
        lines.push(tx);
        const at = vw.base + BigInt(r * vw.cols);
        return h('div', { class: 'ln' }, h('span', { class: 'a mono', text: desk ? '0x' + at.toString(16).toUpperCase().padStart(12, '0') : at.toString(16) }), // 12 digits: a process's 47-bit address space
          h('span', { class: 'hx' }, Array.from({ length: vw.cols }, (_, c) => {
            const off = r * vw.cols + c;
            const b = h('button', { class: 'b mono', type: 'button', tabindex: desk ? '-1' : null, onclick: () => { vw.sel = vw.base + BigInt(off); paint(new Set()); inspect().catch(toastErr); } });
            cells.push(b);
            return b;
          })), tx);
      }));
    }
    const sel = vw.sel == null ? -1 : Number(vw.sel - vw.base);
    cells.forEach((b, i) => {
      const text = vw.ok[i] ? vw.bytes[i].toString(16).padStart(2, '0').toUpperCase() : '??';
      if (b.textContent !== text) { b.textContent = text; b.setAttribute('aria-label', `${hex(vw.base + BigInt(i))}: ${text}`); }
      b.className = 'b mono' + (vw.ok[i] ? '' : ' nr') + (desk && vw.ok[i] && !vw.bytes[i] ? ' z' : '') + (changed.has(i) ? ' chg' : '') + (i === sel ? ' sel' : '');
      if (i === sel) b.setAttribute('aria-current', 'true'); else b.removeAttribute('aria-current');
    });
    lines.forEach((tx, r) => {
      let s = '';
      for (let c = 0; c < vw.cols; c++) { const i = r * vw.cols + c, v = vw.bytes[i]; s += vw.ok[i] && v >= 0x20 && v < 0x7f ? String.fromCharCode(v) : '.'; }
      const c = desk && sel >= r * vw.cols && sel < (r + 1) * vw.cols ? sel - r * vw.cols : -1; // desktop: the selected byte's character marked too
      if (tx.dataset.k === s + c) return;
      tx.dataset.k = s + c;
      if (c < 0) tx.textContent = s; else tx.replaceChildren(s.slice(0, c), h('mark', { text: s[c] }), s.slice(c + 1));
    });
    if (!desk) { where.textContent = vw.sel == null ? '' : `${hex(vw.sel)} · ${describe(vw.sel)}`; return; }
    const d = vw.sel == null ? null : modOff(vw.sel);
    selName.textContent = vw.sel == null ? '' : addrText(hex(vw.sel));
    where.textContent = !d ? '' : d.r ? `${d.text} · ${d.r.protection} · ${t('memdbg.dk.region', { size: fmtBytes(Number(d.r.end - d.r.start)) })}` : d.text;
  }

  async function inspect() {
    if (vw.sel == null) return;
    const at = vw.sel;
    const d = await call('GET', `/view/inspect?session=${sid()}&address=${hex(at)}`);
    if (at !== vw.sel) return;
    const fields = [...Object.keys(SIZE), 'pointer', 'utf8', 'utf16'].filter((k) => k in (d.values || {})).map((name) => {
      const v = d.values[name];
      return { name, text: show(v), readable: v != null, detail: name === 'pointer' && v != null && regionAt(BigInt(v)) ? describe(BigInt(v)) : '' };
    });
    if (desk) {
      // label, value; a pointer jumps the view, any other value opens its menu
      clear(insp, fields.map((f) => [h('dt', { text: shortType(f.name) }),
        h('dd', { class: 'mono' }, f.name === 'pointer' && f.readable ? h('button', { class: 'lnk', type: 'button', title: f.detail || t('memdbg.menu.follow'), onclick: () => open(BigInt(f.text)).catch(toastErr) }, f.text)
          : f.readable ? h('button', { type: 'button', 'aria-haspopup': 'menu', onclick: (e) => fieldMenu(f, e.currentTarget) }, f.text) : h('span', { class: 'muted', text: '—' }))]));
      return;
    }
    if (d.hex) fields.push({ name: 'hex', text: show(d.hex, 'bytes'), readable: false, detail: '' });
    clear(insp, fields.map((f) => row({ t: t('memdbg.type.' + f.name), s: f.detail || null, end: h('span', { class: 'v', text: f.text }), tap: f.readable ? () => fieldMenu(f) : null })));
  }

  async function fieldMenu(f, at) {
    const address = hex(vw.sel), type = f.name === 'pointer' ? 'u64' : f.name;
    const v = await choose(at, { title: `${t('memdbg.type.' + f.name)}: ${f.text}`, text: `${address} · ${describe(vw.sel)}`, items: [
      { value: 'write', icon: 'brush', label: t('memdbg.menu.value'), sub: t('memdbg.menu.value.sub') },
      { value: 'add', icon: 'plus', label: t('memdbg.menu.add') },
      f.name === 'pointer' && { value: 'follow', icon: 'pointer', label: t('memdbg.menu.follow'), sub: f.detail || f.text },
      { value: 'copy', icon: 'copy', label: t('memdbg.menu.copy'), sub: address }] });
    try {
      if (v === 'add') await ui.table.add({ address, type, length: isNum(type) ? undefined : byteLength(type, f.text) || 16 });
      else if (v === 'follow') await open(BigInt(f.text));
      else if (v === 'copy') { if (await copyText(address)) toast(t('memdbg.copied'), 'ok'); }
      else if (v === 'write') await write(address, type, f.text);
    } catch (e) { toastErr(e); }
  }

  // typed: the value from the desktop WRITE band (no prompt)
  async function write(address, type, current, typed) {
    const r = regionAt(BigInt(address));
    if ((!r || !r.protection.includes('w')) && !(await confirmSheet({ title: t('memdbg.write.code'), text: t('memdbg.write.code.text', { where: describe(BigInt(address)) }), ok: t('common.continue'), danger: true }))) return;
    const v = typed ?? await promptSheet({ title: t('memdbg.write.title', { name: address }), text: t('memdbg.write.text', { type: typeName(type), address }), value: current, ok: t('memdbg.write.ok'), validate: (s) => checkValue(type, s) });
    if (v === undefined) return;
    const d = await call('POST', '/write', withSession(type === 'bytes' ? { address, hex: v.trim() } : { address, type, value: wire(type, v) }));
    toast(t('memdbg.write.bytes', { n: d.written, address }), 'ok');
    await refresh(false);
    await inspect();
  }

  // The region or module around the selected byte, as the dump's range to start from.
  const dumpHere = () => { const r = vw.sel != null && regionAt(vw.sel); return dumpSheet(r ? { start: r.start, end: r.end, label: r.name } : {}); };
  // The executable and the libraries: tap one to open it, dump it or copy where it starts.
  async function modules() {
    try { await loadMap(); } catch (e) { toastErr(e); return; }
    let closeFn;
    const list = h('div', { class: 'list mdbg-regs' }, state.modules.length ? state.modules.map((m) => h('button', { class: 'row tap', type: 'button', onclick: async () => {
      const v = await actionSheet({ title: m.name, text: `${hex(m.start)}–${hex(m.end)}`, items: [
        { value: 'mem', icon: 'ram', label: t('memdbg.menu.memory') },
        { value: 'dump', icon: 'download', label: t('memdbg.dump.title'), sub: fmtBytes(Number(m.end - m.start)) },
        { value: 'copy', icon: 'copy', label: t('memdbg.dk.copystart'), sub: hex(m.start) }] });
      if (v === 'copy') { if (await copyText(hex(m.start))) toast(t('memdbg.copied'), 'ok'); return; }
      if (v) closeFn();
      if (v === 'mem') open(m.start).catch(toastErr);
      else if (v === 'dump') dumpSheet({ start: m.start, end: m.end, label: m.name });
    } },
    h('span', { class: 'tx' }, h('span', { class: 't', text: m.name }), h('span', { class: 's mono', text: `${hex(m.start)}–${hex(m.end)}` }),
      h('span', { class: 'd mono', text: [m.protection, fmtBytes(m.size), nRegions(m.regions)].join(' · ') }))))
      : empty('layers', t('memdbg.mod.none'), t('memdbg.mod.none.text')));
    await openSheet({ title: t('memdbg.mod.title'), text: t('memdbg.mod.text'), body: list, onOpen: (c) => { closeFn = c; } });
  }

  async function regions() {
    await loadMap().catch(() => {}); // the list as it is now; the one from attaching when this fails
    // range on its own line: two hex numbers beside the size broke mid-number on a phone
    const list = h('div', { class: 'list mdbg-regs' }, state.regions.map((r) => h('button', { class: 'row tap', type: 'button', onclick: () => { closeFn(); open(r.start).catch(toastErr); } },
      h('span', { class: 'tx' }, h('span', { class: 't', text: r.name || t('memdbg.mem.anonymous') }), h('span', { class: 's mono', text: `${hex(r.start)}–${hex(r.end)}` }),
        h('span', { class: 'd mono', text: [r.protection, r.graphics && t('memdbg.mem.graphics'), fmtBytes(Number(r.end - r.start))].filter(Boolean).join(' · ') })))));
    let closeFn;
    await openSheet({ title: t('memdbg.mem.regions'), text: t('memdbg.mem.regions.text', { n: state.regions.length }), body: list, onOpen: (c) => { closeFn = c; } });
  }

  const live = switchEl(vw.live, (next, b) => { vw.live = next; setSwitch(b, next); }, t('memdbg.mem.live'));
  const hexp = h('div', { class: 'dk-hexp' });
  if (desk) return deskMem();
  shown = h('div', { class: 'mdbg-view', hidden: true },
    h('div', { class: 'mdbg-acts' },
      h('button', { class: 'btn outline icon sm', type: 'button', 'aria-label': t('memdbg.mem.prev'), title: t('memdbg.mem.prev'), onclick: () => page(-1).catch(toastErr) }, icon('back')),
      h('button', { class: 'btn outline icon sm', type: 'button', 'aria-label': t('memdbg.mem.next'), title: t('memdbg.mem.next'), onclick: () => page(1).catch(toastErr) }, icon('chev')),
      h('span', { class: 'mdbg-live' }, t('memdbg.mem.live'), live)),
    h('div', { class: 'mdbg-cols' }, h('div', null, grid, where), h('div', null, sectionLabel(t('memdbg.mem.inspector')), insp)));
  start = h('div', { class: 'list' }, empty('ram', t('memdbg.mem.empty'), t('memdbg.mem.empty.text')));
  const el = h('div', { class: 'mdbg-pane p-mem' }, sectionLabel(t('memdbg.pane.mem')),
    h('div', { class: 'mdbg-card' }, h('div', { class: 'mdbg-go' }, input,
      h('button', { class: 'btn primary', type: 'button', onclick: jump }, t('memdbg.mem.go')),
      h('button', { class: 'btn outline', type: 'button', onclick: regions }, t('memdbg.mem.regions')),
      h('button', { class: 'btn outline', type: 'button', onclick: modules }, t('memdbg.mod.title')),
      h('button', { class: 'btn outline', type: 'button', onclick: dumpHere }, icon('download'), t('memdbg.dump.short'))), hint),
    start, shown, helpNote(t('memdbg.mem.help')));
  return {
    el, open,
    reset: () => { built = ''; start.hidden = false; shown.hidden = true; },
    // live: the changed bytes light up; the inspector is read again only when its bytes moved
    tick: async () => { if (vw.base != null && vw.live && !shown.hidden && (await refresh(false))) await inspect(); },
  };

  // Desktop: the inspector and a WRITE band in the sidebar; go-to, paging and Live above the hex grid. Arrow keys move the
  // selection (past an edge the view moves a line), Page Up/Down a page, the wheel three lines, Enter goes to the WRITE value.
  function deskMem() {
    const wv = { type: 'i32', value: '' }, whint = h('p', { class: 'hint', role: 'alert' });
    const wfield = field({ label: t('memdbg.value'), value: '', oninput: (v) => { wv.value = v; }, onenter: () => doWrite() });
    async function doWrite() {
      const err = vw.sel == null ? t('memdbg.mem.empty') : checkValue(wv.type, wv.value);
      whint.textContent = err;
      whint.classList.toggle('err', !!err);
      if (!err) await write(hex(vw.sel), wv.type, null, wv.value).catch(toastErr);
    }
    // moving past the window: one read at a time, the latest position wins
    let moving = false, again = false;
    async function nav() {
      if (moving) { again = true; return; }
      moving = true;
      try { do { again = false; await refresh(true); } while (again); await inspect(); } catch (e) { toastErr(e); } finally { moving = false; }
      if (grid.contains(document.activeElement) || document.activeElement === document.body) grid.focus({ preventScroll: true });
    }
    const soon = debounce(() => inspect().catch(toastErr), 120);
    grid.addEventListener('keydown', (e) => {
      if (vw.sel == null || e.altKey || e.ctrlKey || e.metaKey) return;
      if (e.key === 'Enter') { e.preventDefault(); wfield.querySelector('input').focus(); return; }
      if (e.key === 'PageDown' || e.key === 'PageUp') { e.preventDefault(); page(e.key === 'PageDown' ? 1 : -1).catch(toastErr); return; }
      const rtl = document.dir === 'rtl' ? -1 : 1, step = { ArrowLeft: -rtl, ArrowRight: rtl, ArrowUp: -vw.cols, ArrowDown: vw.cols }[e.key];
      if (!step) return;
      e.preventDefault();
      const to = vw.sel + BigInt(step);
      if (to < 0n) return;
      vw.sel = to;
      if (to >= vw.base && to < vw.base + BigInt(size())) { paint(new Set()); soon(); return; }
      vw.base += BigInt(to < vw.base ? -vw.cols : vw.cols);
      nav();
    });
    let wheel = 0;
    grid.addEventListener('wheel', (e) => {
      if (vw.base == null) return;
      e.preventDefault();
      wheel += e.deltaY;
      const lines = Math.trunc(wheel / 40) * 3;
      if (!lines) return;
      wheel = 0;
      const next = vw.base + BigInt(lines * vw.cols);
      vw.base = next < 0n ? 0n : next;
      nav();
    }, { passive: false });
    grid.addEventListener('focus', () => { if (vw.sel == null && vw.base != null) { vw.sel = vw.base; paint(new Set()); soon(); } });

    shown = hexp;
    start = h('div', { class: 'dk-none' }, empty('ram', t('memdbg.mem.empty'), t('memdbg.mem.empty.text')));
    hexp.append(grid);
    const liveBtn = h('button', { class: 'btn ghost sm', type: 'button', 'aria-pressed': String(vw.live), onclick: () => { vw.live = !vw.live; liveBtn.setAttribute('aria-pressed', String(vw.live)); liveBtn.firstChild.className = 'dot' + (vw.live ? ' on' : ''); } },
      h('span', { class: 'dot' + (vw.live ? ' on' : '') }), t('memdbg.mem.live'));
    const act = (ic, label, fn) => h('button', { class: 'btn tonal icon sm', type: 'button', 'aria-label': label, title: label, onclick: () => { if (vw.sel != null) fn(hex(vw.sel)); } }, icon(ic));
    const el = h('div', { class: 'mdbg-pane p-mem dk-memg' },
      h('div', { class: 'dk-mainp' },
        h('div', { class: 'fm-tools dk-goto' }, input,
          h('button', { class: 'btn tonal sm', type: 'button', onclick: jump }, t('memdbg.mem.go')),
          h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('memdbg.mem.prev'), title: t('memdbg.mem.prev'), onclick: () => page(-1).catch(toastErr) }, icon('back')),
          h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('memdbg.mem.next'), title: t('memdbg.mem.next'), onclick: () => page(1).catch(toastErr) }, icon('chev')),
          h('div', { class: 'grp end' }, h('button', { class: 'btn tonal sm', type: 'button', title: t('memdbg.dump.title'), onclick: dumpHere }, icon('download'), t('memdbg.dump.short')), liveBtn)),
        hint, start, hexp),
      h('aside', { class: 'md-insp' }, selName, where,
        h('div', { class: 'fm-pv-acts' },
          act('copy', t('memdbg.menu.copy'), async (a) => { if (await copyText(a)) toast(t('memdbg.copied'), 'ok'); }),
          act('plus', t('memdbg.menu.add'), (a) => ui.table.add({ address: a, type: wv.type, length: isNum(wv.type) ? undefined : 16 }).catch(toastErr)),
          act('pointer', t('memdbg.menu.pointers'), (a) => ui.find.pointersTo(a))),
        h('p', { class: 'fm-sh', text: t('memdbg.dk.inspector') }), insp,
        h('p', { class: 'fm-sh', text: t('memdbg.dk.write') }),
        drop({ label: t('memdbg.type'), value: wv.type, options: TYPES.map((x) => ({ value: x, label: typeName(x) })), onChange: (x) => { wv.type = x; } }), wfield, whint,
        h('button', { class: 'btn primary block', type: 'button', onclick: doWrite }, icon('brush'), t('memdbg.write.ok'))));
    hexp.hidden = true;
    return {
      el, open: async (a) => { start.hidden = true; await open(a); grid.focus({ preventScroll: true }); },
      reset: () => { built = ''; start.hidden = false; shown.hidden = true; clear(insp); where.textContent = ''; selName.textContent = ''; },
      tick: async () => { if (vw.base != null && vw.live && !shown.hidden && (await refresh(false))) await inspect(); },
    };
  }
}

// --- regions (desktop screen) --------------------------------------------------------------------

// Every mapping of the process, filtered and sorted in the page (the list is fetched once per attach).
function regionsPane() {
  const rg = state.rg;
  let rows = [], src = null;
  // a module row (view "modules") is a region-like object: size = the bytes mapped, kind = how many regions it has
  const all = () => (rg.view === 'modules' ? state.modules : state.regions);
  const sizeOf = (r) => (r.module ? BigInt(r.size) : r.end - r.start);
  const key = { name: (r) => r.name.toLowerCase(), start: (r) => r.start, end: (r) => r.end, size: sizeOf, prot: (r) => r.protection, kind: (r) => (r.module ? r.regions : (r.graphics ? 2 : 0) + (isSystem(r) ? 1 : 0)) };
  const cols = [['name', t('memdbg.add.label')], ['start', t('memdbg.dk.start')], ['end', t('memdbg.dk.end')], ['size', t('memdbg.col.size')], ['prot', t('memdbg.col.prot')], ['kind', t('memdbg.col.kind')]];
  const heads = cols.map(([k, label]) => h('button', { class: 'col', type: 'button', role: 'columnheader', 'data-k': k, onclick: () => { rg.sort = [k, rg.sort[0] === k ? -rg.sort[1] : 1]; redraw(); } },
    h('span', { text: label }), fi('up', 'i ar')));
  const cnt = h('span', { class: 'dk-cnt' });
  const list = hitList({ label: t('memdbg.mem.regions'), head: [...heads, ''], get: (i) => rows[i], fetch: null, render: regRow, keys: { Enter: (r) => showInMemory(r.start) } });
  list.el.classList.add('rg');

  function compute() {
    const f = PRESETS[rg.preset] || {}, q = rg.q.trim().toLowerCase(), [k, dir] = rg.sort, kf = key[k];
    const ok = rg.view === 'modules' ? (r) => !q || r.name.toLowerCase().includes(q)
      : (r) => (f.writable === undefined || r.protection.includes('w') === f.writable) && (f.executable === undefined || r.protection.includes('x') === f.executable)
      && (f.graphics === undefined || !!r.graphics === f.graphics) && !((f.system === false || rg.hide) && isSystem(r)) && (!q || r.name.toLowerCase().includes(q));
    rows = all().filter(ok).sort((a, b) => { const x = kf(a), y = kf(b); return (x < y ? -1 : x > y ? 1 : 0) * dir; });
    src = all();
  }
  function redraw() {
    compute();
    for (const b of heads) { const on = b.dataset.k === rg.sort[0]; b.setAttribute('aria-sort', on ? (rg.sort[1] > 0 ? 'ascending' : 'descending') : 'none'); b.classList.toggle('on', on); b.lastChild.classList.toggle('dn', on && rg.sort[1] < 0); }
    cnt.replaceChildren(h('b', { class: 'mono', text: fmtNum(rows.length) }), ' ', rows.length === all().length ? t(rg.view === 'modules' ? 'memdbg.mod.n' : 'memdbg.dk.regions.n', { n: rows.length }) : t('memdbg.dk.of', { n: fmtNum(all().length) }));
    list.reset(rows.length);
  }
  function regRow(r, i) {
    return h('div', { class: 'mdbg-hit fm-r', onclick: () => list.focus(i), ondblclick: () => showInMemory(r.start), oncontextmenu: (e) => { e.preventDefault(); list.focus(i); regMenu(r, e); } },
      h('span', { class: r.name ? 'mod' : 'mu', text: r.name || t('memdbg.mem.anonymous') }),
      h('span', { class: 'a mono', text: addrText(hex(r.start)) }),
      h('span', { class: 'mono mu', text: addrText(hex(r.end)) }),
      h('span', { class: 'mono e', text: fmtBytes(Number(sizeOf(r))) }),
      h('span', { class: 'mono pr' }, [...r.protection].map((c) => (c === 'x' ? h('b', { text: c }) : c))),
      r.module ? h('span', { class: 'mu', text: nRegions(r.regions) })
        : h('span', { class: 'fl' }, r.graphics ? h('span', { class: 'badge', text: 'GPU' }) : null, isSystem(r) ? h('span', { class: 'badge', text: t('memdbg.dk.prot.s') }) : null),
      h('button', { class: 'btn ghost icon sm mn', type: 'button', 'aria-label': t('memdbg.dk.more'), title: t('memdbg.dk.more'), 'aria-haspopup': 'menu', onclick: (e) => { e.stopPropagation(); list.focus(i); regMenu(r, e.currentTarget); } }, icon('dots')));
  }
  async function regMenu(r, at) {
    const range = `${hex(r.start)}-${hex(r.end)}`;
    const v = await menuAt(at, [
      { value: 'mem', icon: 'ram', label: t('memdbg.menu.memory') },
      { value: 'scan', icon: 'search', label: t(r.module ? 'memdbg.mod.scan' : 'memdbg.dk.scanregion') },
      { value: 'dump', icon: 'download', label: t('memdbg.dump.title'), sub: fmtBytes(Number(r.end - r.start)) },
      { value: 'start', icon: 'copy', label: t('memdbg.dk.copystart'), sub: hex(r.start) },
      { value: 'range', icon: 'copy', label: t('memdbg.dk.copyrange'), sub: range }]);
    if (v === 'mem') showInMemory(r.start);
    else if (v === 'dump') dumpSheet({ start: r.start, end: r.end, label: r.name });
    else if (v === 'scan') {
      Object.assign(state.scan, { lo: hex(r.start), hi: hex(r.end) });
      setPane('scan');
      ui.scan.setTab('res');
      ui.scan.form();
      toast(state.scan.has ? t('memdbg.dk.range.later') : t('memdbg.dk.range.set'));
    } else if ((v === 'start' || v === 'range') && (await copyText(v === 'start' ? hex(r.start) : range))) toast(t('memdbg.copied'), 'ok');
  }
  const q = h('input', { class: 'field', type: 'search', placeholder: t('memdbg.dk.filter'), 'aria-label': t('memdbg.dk.filter'), autocomplete: 'off', spellcheck: 'false', value: rg.q,
    oninput: debounce(() => { rg.q = q.value; redraw(); }, 150) });
  const hide = () => triBox({ label: t('memdbg.dk.hidesys'), value: rg.hide, two: true, onChange: (v) => { rg.hide = v; hideBox.replaceWith(hideBox = hide()); redraw(); } });
  let hideBox = hide();
  const presets = segmented({ label: t('memdbg.dk.preset'), value: rg.preset, onChange: (k) => { rg.preset = k; redraw(); },
    items: ['all', 'game', 'writable', 'code'].map((k) => ({ id: k, label: t('memdbg.regions.' + k) })) });
  presets.classList.add('fm-vseg');
  // Regions or Modules (the executable and the libraries, each as one row); the map is read again on Refresh
  const regOnly = h('div', { class: 'grp', hidden: rg.view === 'modules' }, presets, hideBox);
  const reload = () => loadMap().then(redraw).catch(toastErr);
  const views = segmented({ label: t('memdbg.mem.regions'), value: rg.view, items: [{ id: 'regions', label: t('memdbg.mem.regions') }, { id: 'modules', label: t('memdbg.mod.title') }],
    onChange: (k) => { rg.view = k; regOnly.hidden = k === 'modules'; if (k === 'modules' && !state.modules.length) reload(); else redraw(); } });
  views.classList.add('fm-vseg');
  const el = h('div', { class: 'mdbg-pane p-regions' },
    h('div', { class: 'fm-tools' }, h('div', { class: 'grp' }, views, cnt),
      h('div', { class: 'grp end' }, h('div', { class: 'fm-search' }, fi('search'), q), regOnly,
        h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('common.refresh'), title: t('common.refresh'), onclick: reload }, icon('refresh')))),
    list.el);
  return { el, show: () => { if (src !== all()) redraw(); else list.show(); } };
}

// --- searches -----------------------------------------------------------------------------------

function findPane() {
  const fd = state.find, desk = state.desk;
  const form = h('div', { class: 'mdbg-form' }), hint = h('p', { class: 'hint', role: 'alert' }), bar = h('div', { class: 'mdbg-run' }), sum = h('div', { class: 'mdbg-sum' });
  const cnt = h('span', { class: 'dk-cnt' }), none = h('div', { class: 'dk-none' }), badge = h('span', { class: 'dk-bdg' }), ht = desk ? headTick(() => sb) : null;
  const hPoints = h('span', { text: t('memdbg.col.points') }), hOff = h('span', { text: t('memdbg.col.offset') }); // pointer paths rename them
  const hits = hitList({ label: t('memdbg.results'), fetch: (offset, limit) => call('GET', `/search/results?session=${sid()}&offset=${offset}&limit=${limit}`),
    ...(desk ? { head: [ht, t('memdbg.dk.index'), t('memdbg.col.address'), t('memdbg.col.detail'), hPoints, hOff, ''], render: deskHit,
      keys: { ' ': (item) => toggle(item), Enter: (item, i, r) => hitMenu(item, r && r.querySelector('.btn')) },
      onDraw: (a, b, n) => { cnt.replaceChildren(...(n ? [h('b', { class: 'mono', text: `${fmtNum(a + 1)}–${fmtNum(b)}` }), ' ', t('memdbg.dk.of', { n: fmtNum(n) })] : [])); } }
      : { head: [t('memdbg.col.address'), t('memdbg.col.found')], render: hitRow }) });
  const kinds = h('div', { class: 'chips', role: 'tablist', 'aria-label': t('memdbg.find.kind') });
  // A pointer path: the chain as the backend hands it (module, base, offsets), so the entry is right again after a restart.
  const chain = (p) => p.offsets.map(offText).join(' › ');
  // leads to the address that was looked for (a page opened on an old search has no target: readable is enough)
  const pathOk = (item) => item.resolved != null && (fd.at == null || BigInt(item.resolved) === fd.at);
  const entryOf = (item) => (item.pointer ? { label: '', pointer: item.pointer, type: isNum(state.scan.type) ? state.scan.type : 'i32' }
    : fd.ran === 'pointers' ? { label: '', pointer: { base: item.address, offsets: [offsetOf(item)] }, type: isNum(state.scan.type) ? state.scan.type : 'i32' }
    : fd.ran === 'text' ? { label: '', address: item.address, type: fd.encoding, length: byteLength(fd.encoding, fd.text) || 16 }
      : { label: '', address: item.address, type: 'bytes', length: fd.pattern.replace(/\s/g, '').length / 2 || 16 }); // 16: the search ran before this page was opened
  const drawSel = () => { hits.draw(); sb.draw(); };
  const sb = selBar({ sel: fd.sel, total: () => hits.count(), selectAll: () => selectHits('search', fd.sel, hits.count()), redraw: drawSel,
    // a pointer hit holds a pointer: writing a game value over it would break it, so only through a table path
    actions: () => hitActions({ sel: fd.sel, bar: sb, entryOf, type: fd.ran === 'pointers' || fd.ran === 'paths' ? null : fd.ran === 'text' ? fd.encoding : 'bytes' })() });
  const toggle = (item) => { if (!fd.sel.delete(item.address)) fd.sel.set(item.address, item); drawSel(); };
  if (ht) sb.ticks.push(ht);
  function deskHit(item, i) {
    const on = fd.sel.has(item.address), d = modOff(item.address), ptr = item.value != null, path = item.pointer;
    return h('div', { class: 'mdbg-hit fm-r', 'aria-selected': String(on), onclick: () => hits.focus(i), ondblclick: (e) => { if (!e.target.closest('button')) showInMemory(item.address); },
      oncontextmenu: (e) => { e.preventDefault(); hits.focus(i); hitMenu(item, e); } },
      cbox(on, t('memdbg.hit.select', { address: item.address }), (e) => { e.stopPropagation(); toggle(item); }),
      h('span', { class: 'n', text: fmtNum(i + 1) }),
      h('span', { class: 'a mono', text: addrText(item.address) }),
      h('span', { class: 'd mono' + (d.mod ? ' mod' : ''), text: d.text }),
      h('span', { class: 'v mono', text: path ? chain(path) : ptr ? addrText(item.value) : '', title: path ? pathText(path) : null }),
      path ? h('span', { class: 'p' }, pathOk(item) ? h('span', { class: 'badge', text: t('memdbg.path.ok') }) : h('span', { class: 'badge warn', text: t('memdbg.path.stale') }))
        : h('span', { class: 'p mono', text: ptr ? '+' + hex(offsetOf(item)) : '' }),
      h('button', { class: 'btn ghost icon sm mn', type: 'button', 'aria-label': t('memdbg.dk.more'), title: t('memdbg.dk.more'), 'aria-haspopup': 'menu', onclick: (e) => { e.stopPropagation(); hits.focus(i); hitMenu(item, e.currentTarget); } }, icon('dots')));
  }

  const offsetOf = (item) => (item.offset != null ? offNum(item.offset) : Number(fd.at - BigInt(item.value)));
  function hitRow(item) {
    const path = item.pointer;
    // a path: where it starts (module+offset) and its offsets; a stale one is marked
    const found = path ? chain(path) + (pathOk(item) ? '' : ' · ' + t('memdbg.path.stale')) : item.value != null ? `${item.value} + ${hex(offsetOf(item))}` : describe(BigInt(item.address));
    const on = fd.sel.has(item.address);
    return h('div', { class: 'mdbg-hit' + (on ? ' on' : '') }, tickBox(on, t('memdbg.hit.select', { address: item.address }), () => toggle(item)),
      h('button', { class: 'm', type: 'button', 'aria-label': t('memdbg.find.open', { address: item.address }), onclick: () => (fd.sel.size ? toggle(item) : hitMenu(item)) },
      h('span', { class: 'a mono' + (path ? ' w' : ''), text: path ? pathBase(path) : item.address }), h('span', { class: 'v mono', text: found })));
  }
  async function hitMenu(item, at) {
    const path = item.pointer;
    const v = await choose(at, { title: path ? pathBase(path) : item.address, text: path ? pathText(path) : describe(BigInt(item.address)), items: [
      { value: 'mem', icon: 'ram', label: t('memdbg.menu.memory') },
      path && item.resolved && { value: 'lead', icon: 'pointer', label: t('memdbg.menu.follow'), sub: item.resolved },
      { value: 'add', icon: 'plus', label: fd.ran === 'pointers' || path ? t('memdbg.menu.add_path') : t('memdbg.menu.add') },
      { value: 'copy', icon: 'copy', label: t('memdbg.menu.copy'), sub: item.address }] });
    if (v === 'mem') showInMemory(item.address);
    else if (v === 'lead') showInMemory(item.resolved);
    else if (v === 'copy') { if (await copyText(item.address)) toast(t('memdbg.copied'), 'ok'); }
    else if (v === 'add') {
      setPane('table');
      ui.table.add(entryOf(item));
    }
  }

  // Desktop sidebar: the kind, its fields, then the same range and protection bands as the scanner (pointers ignore them).
  function deskForm() {
    const set = (k) => (v) => { fd[k] = v; };
    return [
      // four kinds: a dropdown (a row of four tabs is wider than the sidebar)
      h('div', { class: 'dk-sec' }, drop({ label: t('memdbg.find.kind'), value: fd.kind, onChange: (k) => { fd.kind = k; drawForm(); },
        options: ['pattern', 'text', 'pointers', 'paths'].map((k) => ({ value: k, label: t('memdbg.find.' + k) })) })),
      fd.kind === 'pattern' ? sec(t('memdbg.find.pattern'), field({ label: t('memdbg.find.pattern.label'), value: fd.pattern, placeholder: '48 8B ?? 05', oninput: set('pattern'), onenter: run }))
        : fd.kind === 'text' ? sec(t('memdbg.find.text'), field({ label: t('memdbg.find.text.label'), bare: true, value: fd.text, oninput: set('text'), onenter: run }),
          drop({ label: t('memdbg.find.encoding'), value: fd.encoding, options: ['utf8', 'utf16'].map((x) => ({ value: x, label: typeName(x) })), onChange: set('encoding') }),
          h('span', { class: 'mdbg-live' }, t('memdbg.find.case'), switchEl(fd.cs, (next, b) => { fd.cs = next; setSwitch(b, next); }, t('memdbg.find.case'))))
          : sec(t('memdbg.find.' + fd.kind), field({ label: t('memdbg.find.target'), value: fd.target, placeholder: '0x200001010', oninput: set('target'), onenter: run }),
            field({ label: t('memdbg.find.span'), value: fd.span, oninput: set('span'), onenter: run }),
            fd.kind === 'paths' ? drop({ label: t('memdbg.find.depth'), value: fd.depth, options: DEPTHS.map((n) => ({ value: n, label: t('memdbg.find.depth.n', { n }) })), onChange: set('depth') }) : null,
            h('p', { class: 'dk-note muted', text: t(fd.kind === 'paths' ? 'memdbg.find.paths.help' : 'memdbg.find.pointers.help') })),
      fd.kind === 'pointers' ? null : regionSecs(fd.kind === 'paths' ? fd.pp : fd, drawForm, false),
    ];
  }

  function drawForm() {
    hint.textContent = '';
    if (desk) { clear(form, deskForm(), hint); return; }
    clear(kinds, ['pattern', 'text', 'pointers', 'paths'].map((k) => h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(k === fd.kind), onclick: () => { fd.kind = k; drawForm(); } }, t('memdbg.find.' + k))));
    const o = fd.kind === 'paths' ? fd.pp : fd; // pointer paths keep their own place to look: game data
    const preset = presetPick(o.preset, o.range, async (x) => {
      if (x === 'custom') { const r = await askRange(); if (r) o.range = r; else x = o.range ? 'custom' : 'game'; }
      o.preset = x;
      drawForm();
    });
    clear(form, fd.kind === 'pattern' ? [field({ label: t('memdbg.find.pattern.label'), value: fd.pattern, placeholder: '48 8B ?? 05', oninput: (v) => { fd.pattern = v; }, onenter: run }), preset]
      : fd.kind === 'text' ? [field({ label: t('memdbg.find.text.label'), value: fd.text, oninput: (v) => { fd.text = v; }, onenter: run }),
        h('div', { class: 'mdbg-two' },
          pick({ label: t('memdbg.find.encoding'), value: fd.encoding, options: ['utf8', 'utf16'].map((x) => ({ value: x, label: typeName(x) })), onChange: (x) => { fd.encoding = x; } }),
          h('span', { class: 'mdbg-live' }, t('memdbg.find.case'), switchEl(fd.cs, (next, b) => { fd.cs = next; setSwitch(b, next); }, t('memdbg.find.case')))), preset]
      : [h('div', { class: 'mdbg-two' }, field({ label: t('memdbg.find.target'), value: fd.target, placeholder: '0x200001010', oninput: (v) => { fd.target = v; }, onenter: run }),
        field({ label: t('memdbg.find.span'), value: fd.span, oninput: (v) => { fd.span = v; }, onenter: run })),
      fd.kind === 'paths' ? h('div', { class: 'mdbg-two' }, pick({ label: t('memdbg.find.depth'), value: fd.depth, options: DEPTHS.map((n) => ({ value: n, label: t('memdbg.find.depth.n', { n }) })), onChange: (x) => { fd.depth = x; } }), preset) : null,
      h('p', { class: 'hint', text: t(fd.kind === 'paths' ? 'memdbg.find.paths.help' : 'memdbg.find.pointers.help') })],
    hint);
  }
  function drawBar() {
    const s = fd.status || {};
    if (desk) {
      const cancel = () => call('POST', '/search/cancel', withSession()).catch(toastErr);
      clear(bar, fd.busy ? runBar(s, cancel) : h('button', { class: 'btn primary block', type: 'button', onclick: run }, icon('search'), t('memdbg.find.start')));
      const n = !fd.busy && s.state === 'done' ? s.count || 0 : 0;
      clear(none, n ? null : empty('search', fd.busy ? t('memdbg.dk.running') : s.state === 'done' ? t('memdbg.dk.nofind') : t('memdbg.dk.nosearch')));
      none.hidden = !!n;
      clear(badge, n && s.truncated ? h('span', { class: 'badge warn', text: t('memdbg.truncated') }) : null);
      return;
    }
    clear(bar, fd.busy ? runBar(s, () => call('POST', '/search/cancel', withSession()).catch(toastErr))
      : h('button', { class: 'btn primary lg block', type: 'button', onclick: run }, icon('search'), t('memdbg.find.start')));
    clear(sum, !fd.busy && fd.status && fd.status.state !== 'idle' ? h('p', { class: 'n', role: 'status' }, h('b', { class: 'mono', text: fmtNum(s.count || 0) }), ' ', t('memdbg.hits', { n: s.count || 0 }),
      s.truncated ? h('span', { class: 'badge warn', text: t('memdbg.truncated') }) : null) : null);
  }

  async function run() {
    if (fd.busy) return;
    hint.classList.add('err');
    hint.textContent = '';
    try {
      const o = fd.kind === 'paths' ? fd.pp : fd;
      // regions always go out, {} for "everything readable": a search that names none looks at game data only (API.md)
      const regions = desk && fd.kind !== 'pointers' ? await deskRegions(o) : regionsOf(o.preset, o.range), body = withSession({ regions: regions || {} });
      if (fd.kind === 'pattern') {
        const digits = fd.pattern.replace(/\s/g, '');
        if (!/^([0-9a-f?]{2})+$/i.test(digits) || !/[0-9a-f]/i.test(digits)) throw new Error(t('memdbg.find.pattern.bad'));
        body.pattern = fd.pattern.trim();
      } else if (fd.kind === 'text') {
        if (!fd.text) throw new Error(t('memdbg.value.empty'));
        Object.assign(body, { text: fd.text, encoding: fd.encoding, caseSensitive: fd.cs });
      } else {
        fd.at = await evalExpr(fd.target);
        if (!/^(0x[0-9a-f]+|\d+)$/i.test(fd.span.trim())) throw new Error(t('memdbg.value.int'));
        Object.assign(body, { target: hex(fd.at), maxOffset: Number(fd.span.trim()) });
        if (fd.kind === 'paths') body.depth = fd.depth; else delete body.regions; // pointers: the API's own default, game data
      }
      await call('POST', '/search/' + fd.kind, body);
      fd.ran = fd.kind;
      fd.busy = true;
      fd.status = { state: 'running', progress: 0, count: 0 };
      fd.sel.clear(); // the last search's rows and count are gone on the server: off the screen too
      hits.reset(0);
      sb.draw();
      drawBar();
      follow('search', settle);
    } catch (e) { hint.textContent = e.message; }
  }
  function settle(s, err) {
    if (err) { fd.busy = false; toastErr(err); drawBar(); return; }
    fd.status = s;
    fd.busy = s.state === 'running';
    drawBar();
    if (fd.busy) return;
    if (s.kind) fd.ran = s.kind;
    hits.el.classList.toggle('np', fd.ran !== 'pointers' && fd.ran !== 'paths'); // desktop: the two last columns only for pointers and paths
    hPoints.textContent = t(fd.ran === 'paths' ? 'memdbg.col.chain' : 'memdbg.col.points');
    hOff.textContent = t(fd.ran === 'paths' ? 'memdbg.col.leads' : 'memdbg.col.offset');
    if (s.state === 'failed') toast(s.error || t('memdbg.scan.failed'), 'err', 4200);
    fd.sel.clear();
    hits.reset(s.state === 'done' ? s.count : 0);
    sb.draw();
  }

  const el = desk ? h('div', { class: 'mdbg-pane p-find dk-split' }, h('aside', { class: 'fm-side' }, h('div', { class: 'fm-drives' }, form), bar),
    h('div', { class: 'dk-mainp' }, h('div', { class: 'fm-tools' }, h('div', { class: 'grp' }, h('span', { class: 'dk-t', text: t('memdbg.dk.find.t') })), sb.el, h('div', { class: 'grp end' }, badge, cnt)), hits.el, none))
    : h('div', { class: 'mdbg-pane p-find' }, sectionLabel(t('memdbg.pane.find')), h('div', { class: 'mdbg-card' }, kinds, form, bar), sum, sb.el, hits.el);
  return {
    el, hits,
    restore: () => { drawForm(); drawBar(); hits.reset(0); follow('search', (st, e) => { if (e) return; if (st.kind && st.kind !== fd.kind && st.state !== 'idle') { fd.kind = st.kind; drawForm(); } settle(st); }); },
    pointersTo: (address) => { setPane('find'); fd.kind = 'pointers'; fd.target = address; drawForm(); run(); },
    // not started at once: a path search walks the memory once per level, the depth is the user's to pick first
    pathsTo: (address) => { setPane('find'); fd.kind = 'paths'; fd.target = address; drawForm(); },
  };
}

// --- memory dump --------------------------------------------------------------------------------

// A range of the game's memory into a file on the console (API.md: Memory dump), fetched with the file manager's
// download. given: {start, end (BigInt), label}. One sheet: the range, then the progress, then the file. It only reads.
async function dumpSheet(given = {}) {
  const vals = { start: given.start != null ? hex(given.start) : '', end: given.end != null ? hex(given.end) : '' };
  const box = h('div', { class: 'mdbg-form mdbg-dump' }), hint = h('p', { class: 'hint', role: 'alert' });
  let closeFn, shown = true;
  const fileRow = (s) => row({ ic: 'file', t: s.file, s: [fmtBytes(s.count), s.unreadable ? t('memdbg.dump.zeros', { size: fmtBytes(s.unreadable) }) : ''].filter(Boolean).join(' · '),
    end: h('a', { class: 'btn primary sm', href: '/api/v1/files/download?path=' + enc(s.path), download: s.file }, icon('download'), t('memdbg.dump.get')), cls: 'mdbg-df' });
  const inFiles = (s) => h('button', { class: 'btn outline', type: 'button', onclick: () => { closeFn(); go('files', ...s.path.split('/').filter(Boolean).slice(0, -1)); } }, fi('folder'), t('memdbg.dump.folder'));
  function form(last) {
    clear(box,
      h('div', { class: 'mdbg-two' },
        field({ label: t('memdbg.dk.start'), value: vals.start, placeholder: 'eboot', oninput: (v) => { vals.start = v; }, onenter: start }),
        field({ label: t('memdbg.dk.end'), value: vals.end, placeholder: 'eboot+0x100000', oninput: (v) => { vals.end = v; }, onenter: start })),
      h('p', { class: 'hint', text: t('memdbg.dump.help') }), hint,
      h('button', { class: 'btn primary block', type: 'button', onclick: start }, icon('download'), t('memdbg.dump.start')),
      last && last.state === 'done' ? [sectionLabel(t('memdbg.dump.last')), h('div', { class: 'list' }, fileRow(last)), h('div', { class: 'mdbg-acts' }, inFiles(last))] : null);
  }
  const running = (s) => clear(box, h('p', { class: 'mono mdbg-dn', text: s.file }),
    runBar(s, () => call('POST', '/dump/cancel', withSession()).catch(toastErr),
      t('memdbg.dump.progress', { pct: fmtPct(s.progress || 0), done: fmtBytes(s.count || 0), size: fmtBytes(s.size || 0), s: ((s.elapsedMs || 0) / 1000).toFixed(1) })),
    h('p', { class: 'hint', text: t('memdbg.dump.running') }));
  function settle(s, err) {
    if (!shown) { if (s && s.state === 'done') toast(t('memdbg.dump.done', { file: s.file }), 'ok'); return; } // the sheet was closed: the dump went on
    hint.textContent = '';
    if (err || s.state === 'failed') { form(); hint.textContent = err ? err.message : s.error || t('memdbg.scan.failed'); hint.classList.add('err'); return; }
    if (s.state === 'running') { running(s); return; }
    if (s.state === 'cancelled') toast(t('memdbg.scan.cancelled'));
    form(s);
  }
  async function start() {
    hint.textContent = '';
    try {
      const a = await evalExpr(vals.start), b = await evalExpr(vals.end);
      if (b <= a) throw new Error(t('memdbg.dk.range.bad'));
      running(await call('POST', '/dump', withSession({ start: hex(a), end: hex(b), label: given.label || undefined })));
      follow('dump', settle);
    } catch (e) { hint.textContent = e.message; hint.classList.add('err'); }
  }
  form();
  // a dump started earlier in this session: its progress, or its file under the form
  call('GET', `/dump/status?session=${sid()}`).then((s) => { if (s.state === 'running') { running(s); follow('dump', settle); } else if (s.state === 'done' && shown) form(s); }).catch(() => {});
  await openSheet({ title: t('memdbg.dump.title'), text: given.label || undefined, body: box, onOpen: (c) => { closeFn = c; } });
  shown = false;
}

// --- page ---------------------------------------------------------------------------------------

function setPane(id) {
  if (state.desk && id === 'table') { id = 'scan'; state.scan.tab = 'table'; } // desktop: the table is Scanner's Bookmarks tab
  state.pane = id;
  state.root.dataset.pane = id;
  ui.seg.set(id);
  // a list drawn while its pane was hidden had no height to fill
  if (id === 'scan' || id === 'table') ui.scan.hits.show();
  if (id === 'table' && state.session) ui.table.load().catch(toastErr);
  if (id === 'find') ui.find.hits.show();
  if (!state.desk) return;
  if (id === 'scan') ui.scan.setTab(state.scan.tab);
  if (id === 'regions') ui.regions.show();
  ui.top();
}

// Desktop frame: one card under the site's header, as wide and tall as the window allows: a toolbar (the screens, the
// process), the screen (a sidebar beside a table), a status bar. Each panel scrolls on its own.
const MODES = { scan: 'memdbg.dk.nav.scan', mem: 'memdbg.pane.mem', regions: 'memdbg.mem.regions', find: 'memdbg.dk.nav.find' };
function deskFrame(root) {
  const proc = h('div', { class: 'grp end dk-proc' }), st = h('div', { class: 'fm-foot', role: 'status' });
  let sig = '';
  ui.top = () => {
    const p = state.proc, n = frozen().length, off = state.offline;
    const now = [p && p.pid, state.session, off, n, state.pane].join('|');
    if (now === sig) return;
    sig = now;
    const name = p ? [p.name, p.titleId].filter(Boolean).join(' · ') : '';
    clear(proc, p ? [procArt(p), h('span', { class: 'tx' }, h('span', { class: 't' }, procName(p)), h('span', { class: 's', text: [p.titleId && p.name, t('memdbg.attach.pid', { pid: p.pid })].filter(Boolean).join(' · ') }))] : null,
      h('span', { class: 'pill' + (state.session && !off ? ' ok' : '') }, h('span', { class: 'dot' + (off ? ' wait' : state.session ? ' on' : '') }),
        off ? t('memdbg.dk.offline') : state.session ? t('memdbg.attach.attached') : t('memdbg.attach.detached')),
      h('button', { class: 'btn tonal sm', type: 'button', onclick: chooseProcess }, p ? t('memdbg.attach.change') : t('memdbg.attach.choose')));
    const part = (k, v) => h('span', null, k + ': ', h('span', { class: 'on', text: v }));
    clear(st, part(t('memdbg.dk.mode'), t(MODES[state.pane])),
      part(t('memdbg.dk.status'), off ? t('memdbg.dk.offline') : state.session ? t('memdbg.dk.connected', { host: location.hostname }) : t('memdbg.attach.detached')),
      p ? part(t('memdbg.dk.process'), t('memdbg.dk.proc', { name, pid: p.pid })) : null,
      n ? h('button', { class: 'fm-lock dk-frz', type: 'button', title: t('memdbg.dk.bookmarks'), onclick: () => setPane('table') }, icon('lock'), t('memdbg.bulk.frozen', { n })) : null);
  };
  ui.seg.classList.add('fm-vseg');
  root.append(h('div', { class: 'dk' },
    // the path as the Files tab's crumbs: Console > Memory Debugger
    h('div', { class: 'fm-top' }, h('nav', { class: 'fm-crumbs', 'aria-label': t('memdbg.title') },
      h('span', { class: 'sg' }, h('button', { class: 'cr', type: 'button', onclick: () => go('console') }, icon('back'), h('span', { text: t('tab.console') }))),
      h('span', { class: 'sg last' }, icon('chev', 'i sep'), h('h1', { class: 'cr on', 'aria-current': 'page' }, h('span', { text: t('memdbg.title') })))), ui.seg, proc),
    h('div', { class: 'dk-body' }, ui.attach, ui.body), st));
  ui.top();
}

// The page's parts for the window's width: phones get the panes one under another, desktop the frame. A session lives
// in state and the backend, so crossing the breakpoint redraws without attaching again.
function build(root) {
  const desk = (state.desk = wide.matches), sc = state.scan;
  if (desk && state.pane === 'table') { state.pane = 'scan'; sc.tab = 'table'; }
  if (!desk && state.pane === 'regions') state.pane = 'mem';
  for (const o of [sc, state.find, state.find.pp]) {
    if (desk && o.preset === 'custom') Object.assign(o, { preset: 'all', lo: o.range ? o.range.start : '', hi: o.range ? o.range.end : '' });
    if (!desk && o.preset === 'flags') o.preset = 'game';
  }
  root.className = 'mdbg' + (desk ? ' desk' : '');
  root.dataset.pane = state.pane;
  ui = { attach: h('div', { class: 'mdbg-att' }, desk ? null : h('div', { class: 'tsum' }, h('span', { class: 'sk box' }), h('div', { class: 'tx' }, h('span', { class: 'sk ln' }), h('span', { class: 'sk ln2' })))),
    frz: h('div', { class: 'mdbg-frz', role: 'status', hidden: true }), body: h('div', { class: 'mdbg-body', hidden: true }) };
  ui.seg = segmented({ label: t('memdbg.title'), value: state.pane, onChange: setPane,
    items: desk ? [{ id: 'scan', label: t('memdbg.dk.nav.scan'), icon: 'search' }, { id: 'mem', label: t('memdbg.pane.mem'), icon: 'ram' },
      { id: 'regions', label: t('memdbg.mem.regions'), icon: 'layers' }, { id: 'find', label: t('memdbg.dk.nav.find'), icon: 'bars' }]
      : [{ id: 'scan', label: t('memdbg.pane.scan'), icon: 'search' }, { id: 'table', label: t('memdbg.pane.table'), icon: 'scroll' },
        { id: 'mem', label: t('memdbg.pane.mem'), icon: 'ram' }, { id: 'find', label: t('memdbg.pane.find'), icon: 'compass' }] });
  ui.scan = scanPane();
  ui.table = tablePane();
  ui.mem = memPane();
  ui.find = findPane();
  if (desk) {
    ui.regions = regionsPane();
    ui.scan.tableHost.append(ui.table.body);
    ui.body.append(h('div', { class: 'mdbg-panes' }, ['scan', 'mem', 'regions', 'find'].map((p) => ui[p].el)));
    deskFrame(root);
    return;
  }
  ui.body.append(ui.seg, h('div', { class: 'mdbg-panes' }, PANES.map((p) => ui[p].el)));
  root.append(crumb(t('tab.console'), () => go('console')), pageHead({ title: t('memdbg.title'), sub: t('memdbg.lead') }), helpNote(t('memdbg.offline')), ui.attach, ui.frz, ui.body);
}

// The attached session drawn into freshly built parts.
async function redrawSession() {
  drawAttach();
  ui.scan.restore();
  ui.find.restore();
  ui.mem.reset();
  await ui.table.load();
}

wide.addEventListener('change', () => {
  if (!alive()) return;
  state.root.replaceChildren();
  build(state.root);
  if (state.session) redrawSession().catch(toastErr); else drawAttach();
  setPane(state.pane);
});

// Console page part: #/console/memdbg.
export function memdbgView() {
  const root = h('div', { class: 'mdbg' });
  state.root = root;
  build(root);
  state.session = '';
  state.booting = (state.booting || Promise.resolve()).then(boot); // a page drawn twice in a row must not attach twice
  clearInterval(state.timer);
  state.timer = setInterval(tick, 1000);
  return root;
}

export const memdbgRow = () => row({ ic: 'bug', t: t('memdbg.title'), s: t('memdbg.row.sub'), tap: () => go('console', 'memdbg'), end: icon('chev', 'i chev') });
