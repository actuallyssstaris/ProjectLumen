// Themes editor state, shared by its pages (fields, preview, layout manager, pictures). One theme at a time: its saved
// values, the unsaved changes (pending, null = back to stock), and the personal parts (layout.json, our custom tabs),
// each with what was loaded and what the page holds now. Undo/redo snapshots cover all of it (100 steps,
// cleared on Save). Nothing reaches the console before Save (themes contract r2 D22).
import { get, put, post, enc } from '../../../api.js';
import { fields } from './common.js';
import { jsonEtag } from './common.js';
import { pageMap } from './pages.js';
import { normLayout, layoutBody, sameLayout, mergeLayout } from './layoutdata.js';

export const ed = {
  name: '', theme: null, loading: null, cat: null, map: null,
  pending: new Map(), invalid: new Map(),
  undo: [], redo: [], subs: new Set(),
  layout: null,     // {base, work, etag, notes}
  tabs: null,       // {base, work} from /themes/layout/tabs, or {error}
  games: null,      // GET /themes/games
  covers: null,     // GET /themes/covers
  assets: null,     // Promise of GET /themes/{name}/assets
  beforeSave: [],   // async jobs run before a save (the layout manager makes folder mosaics)
};
const MAX_UNDO = 100;

// --- values ----------------------------------------------------------------------------------------------------------

export const field = (key) => (ed.cat ? ed.cat.byKey.get(key) : null);
export const stockOf = (key) => { const f = field(key); return f ? f.stock : undefined; };
export const savedOf = (key) => (ed.theme ? ed.theme.values[key] : undefined);
export function valueOf(key) {
  if (ed.pending.has(key)) { const v = ed.pending.get(key); return v === null ? stockOf(key) : v; }
  return savedOf(key);
}
export const isSet = (key) => (ed.pending.has(key) ? ed.pending.get(key) !== null : !!(ed.theme && ed.theme.set && ed.theme.set.includes(key)));
// Every value as the page has it now ({key: typed value}).
export function values() {
  const out = { ...(ed.theme ? ed.theme.values : {}) };
  for (const [k, v] of ed.pending) out[k] = v === null ? stockOf(k) : v;
  return out;
}
export function stockValues() {
  const out = {};
  if (ed.cat) for (const f of ed.cat.fields) out[f.key] = f.stock;
  return out;
}
const same = (a, b) => String(a) === String(b);

// The catalog range for numbers (the server answers 400 out of range, contract r2 D32).
export function clampValue(key, v) {
  const f = field(key);
  if (!f || f.type !== 'num' || typeof v !== 'number') return v;
  if (!Number.isFinite(v)) return savedOf(key);
  return Math.min(Number(f.max), Math.max(Number(f.min), v));
}

// Change values ({key: value | null}); one undo step unless undo = false (a drag records its own step).
export function setValues(obj, { undo = true, soft = false } = {}) {
  let any = false;
  for (const [k, raw] of Object.entries(obj)) {
    const v = raw === null ? null : clampValue(k, raw);
    if (v !== null && same(v, valueOf(k)) && (!ed.pending.has(k) || ed.pending.get(k) !== null)) continue;
    if (!any && undo) pushUndo();
    any = true;
    ed.invalid.delete(k);
    if (v !== null && same(v, savedOf(k)) && !(ed.pending.get(k) === null)) ed.pending.delete(k);
    else if (v === null && !isSetSaved(k)) ed.pending.delete(k);
    else ed.pending.set(k, v);
  }
  if (any) notify(soft ? 'soft' : '');
  return any;
}
const isSetSaved = (k) => !!(ed.theme && ed.theme.set && ed.theme.set.includes(k));
export const setValue = (key, v, o) => setValues({ [key]: v }, o);

// --- undo / redo -----------------------------------------------------------------------------------------------------

const snap = () => JSON.stringify({ p: [...ed.pending], l: ed.layout && layoutBody(ed.layout.work), t: ed.tabs && ed.tabs.work });
function restore(s) {
  const o = JSON.parse(s);
  ed.pending = new Map(o.p);
  if (ed.layout && o.l) ed.layout.work = normLayout(o.l);
  if (ed.tabs && o.t) ed.tabs.work = o.t;
}
export function pushUndo() {
  ed.undo.push(snap());
  if (ed.undo.length > MAX_UNDO) ed.undo.shift();
  ed.redo.length = 0;
}
export function undo() { if (!ed.undo.length) return; ed.redo.push(snap()); restore(ed.undo.pop()); notify(); }
export function redo() { if (!ed.redo.length) return; ed.undo.push(snap()); restore(ed.redo.pop()); notify(); }

// --- personal parts ----------------------------------------------------------------------------------------------------

// Change the layout working copy through fn(layout); one undo step.
export function editLayout(fn) {
  if (!ed.layout) return;
  pushUndo();
  fn(ed.layout.work);
  notify();
}
export function editTabs(fn) { if (!ed.tabs || !ed.tabs.work) return; pushUndo(); fn(ed.tabs.work); notify(); }

export const layoutDirty = () => !!(ed.layout && !sameLayout(ed.layout.base, ed.layout.work));
export const tabsDirty = () => !!(ed.tabs && ed.tabs.work && JSON.stringify(ed.tabs.base) !== JSON.stringify(ed.tabs.work));
export const dirtyCount = () => ed.pending.size + (layoutDirty() ? 1 : 0) + (tabsDirty() ? 1 : 0);

// --- listeners ---------------------------------------------------------------------------------------------------------

// kind 'soft' = a slider or a drag still moving: the preview follows, field lists wait for the end.
export function notify(kind = '') { for (const fn of [...ed.subs]) { try { fn(kind); } catch (e) { console.error(e); } } }
// fn runs on every change while el is on the page.
export function watch(el, fn) {
  const wrap = (kind) => { if (!el.isConnected) { if (el.dataset.seen) ed.subs.delete(wrap); return; } el.dataset.seen = '1'; fn(kind); };
  ed.subs.add(wrap);
  return wrap;
}

// --- loading -----------------------------------------------------------------------------------------------------------

export function loadTheme(name) {
  if (ed.name !== name) {
    Object.assign(ed, { name, theme: null, loading: null, assets: null });
    ed.pending.clear(); ed.invalid.clear(); ed.undo.length = 0; ed.redo.length = 0;
  }
  const cat = ed.cat ? Promise.resolve(ed.cat) : fields().then((c) => { ed.cat = c; ed.map = pageMap(c.fields); return c; });
  if (ed.theme) return cat.then(() => ed.theme);
  if (!ed.loading) ed.loading = Promise.all([cat, get('/themes/' + enc(name))]).then(([, d]) => { ed.theme = d; ed.loading = null; return d; },
    (e) => { ed.loading = null; throw e; });
  return ed.loading;
}
export const loadAssets = () => (ed.assets = ed.assets || get('/themes/' + enc(ed.name) + '/assets').catch((e) => { ed.assets = null; throw e; }));
export function assetsChanged() { ed.assets = null; notify(); }

export async function loadLayout(force) {
  if (ed.layout && !force) return ed.layout;
  const r = await jsonEtag('GET', '/themes/layout');
  const data = normLayout(r.data);
  if (ed.layout && force && layoutDirty()) {      // keep the page's changes on top of the console's file
    ed.layout = { base: data, work: mergeLayout(ed.layout.base, data, ed.layout.work), etag: r.etag, notes: (r.data && r.data.notes) || [] };
  } else ed.layout = { base: data, work: normLayout(data), etag: r.etag, notes: (r.data && r.data.notes) || [] };
  return ed.layout;
}
export async function loadTabs(force) {
  if (ed.tabs && ed.tabs.work && !force) return ed.tabs;
  try { const d = await get('/themes/layout/tabs'); ed.tabs = { base: JSON.parse(JSON.stringify(d)), work: d }; }
  catch (e) { ed.tabs = { error: e }; }
  return ed.tabs;
}
export async function loadGames(force) {
  if (ed.games && !force) return ed.games;
  ed.games = await get('/themes/games');
  return ed.games;
}
export async function loadCovers(force) {
  if (ed.covers && !force) return ed.covers;
  ed.covers = await get('/themes/covers');
  return ed.covers;
}

// --- saving ------------------------------------------------------------------------------------------------------------

// PUT /themes/layout with If-Match; on 412 the page's changes go onto the console's copy and it is sent once more.
async function saveLayout() {
  const L = ed.layout;
  const send = (etag) => jsonEtag('PUT', '/themes/layout', layoutBody(L.work), { 'If-Match': etag || '*' });
  let r, merged = false;
  try { r = await send(L.etag); } catch (e) {
    if (e.status !== 412) throw e;
    const cur = e.detail && e.detail.layout ? { data: e.detail.layout, etag: e.detail.etag || e.etag } : await jsonEtag('GET', '/themes/layout');
    L.work = mergeLayout(L.base, cur.data, L.work);
    L.base = normLayout(cur.data);
    L.etag = cur.etag;
    merged = true;
    r = await send(L.etag);
  }
  const data = normLayout(r.data || L.work);
  ed.layout = { base: data, work: normLayout(data), etag: r.etag || L.etag, notes: [] };
  return merged;
}

// Save everything that changed: theme values, layout, our tabs. apply = also make the theme the active one.
// -> {merged, reloaded}; on 400 invalid_value the field is marked and the error thrown.
export async function saveAll(apply) {
  const out = { merged: false, reloaded: false };
  if (ed.pending.size) {
    const body = Object.fromEntries(ed.pending);
    try {
      const r = await put('/themes/' + enc(ed.name), { values: body });
      ed.theme = r;
      ed.pending.clear();
      out.reloaded = !!r.reloaded;
    } catch (e) {
      const f = e.detail && e.detail.field;
      if (f) ed.invalid.set(f, e.message);
      notify();
      throw e;
    }
  }
  for (const fn of ed.beforeSave) await fn();
  if (layoutDirty()) out.merged = await saveLayout();
  if (tabsDirty()) {
    const w = ed.tabs.work, b = ed.tabs.base;
    const slots = (x) => (x.tabs || []).map((t) => t.slot);
    const body = { tabs: w.tabs.map((t) => ({ slot: t.slot, name: t.name, icon: t.icon, visible: t.visible, titles: t.titles })), order: slots(w),
      create: slots(w).filter((s) => !slots(b).includes(s)), delete: slots(b).filter((s) => !slots(w).includes(s)) };
    if (JSON.stringify(w.stock) !== JSON.stringify(b.stock)) body.stock = (w.stock || []).map((s) => ({ id: s.id, visible: s.visible }));
    const d = await put('/themes/layout/tabs', body);
    ed.tabs = { base: JSON.parse(JSON.stringify(d)), work: d };
  }
  if (apply && !ed.theme.active) { await post('/themes/' + enc(ed.name) + '/use'); ed.theme.active = true; out.reloaded = true; }
  ed.undo.length = 0; ed.redo.length = 0;
  notify();
  return out;
}

export function discardAll() {
  ed.pending.clear(); ed.invalid.clear();
  if (ed.layout) ed.layout.work = normLayout(ed.layout.base);
  if (ed.tabs && ed.tabs.work) ed.tabs.work = JSON.parse(JSON.stringify(ed.tabs.base));
  ed.undo.length = 0; ed.redo.length = 0;
  notify();
}

// The assets page or the code page changed the theme behind the editor: read it again next time (unsaved edits stay).
export function themeChanged(name) {
  if (ed.name !== name) return;
  ed.theme = null;
  ed.assets = null;
}
