// Payloads: installed list + upload (then packages and game images), autostart order, catalog, plugins.
// Route: #/payloads/<installed|autostart|catalog|plugins>
import { h, icon, clear, row, skeletonRows, errorState, empty, debounce } from '../ui/dom.js';
import { t, fmtBytes } from '../i18n.js';
import { get, post, patch, del } from '../api.js';
import { go } from '../router.js';
import { on } from '../sse.js';
import { toast, toastErr } from '../ui/toast.js';
import { actionSheet, confirmSheet, openSheet } from '../ui/sheet.js';
import { withApproval } from '../ui/approve.js';
import { pageHead, sectionLabel, segmented } from '../ui/kit.js';
import { uploadCard } from './payloads/upload.js';
import { autostartView } from './payloads/autostart.js';
import { catalogView } from './payloads/catalog.js';
import { pluginsView } from './payloads/plugins.js';
import { packagesSection } from './payloads/packages.js';
import { imagesSection } from './payloads/images.js';

const SEGS = [['installed', 'box'], ['games', 'pad'], ['autostart', 'sparkles'], ['catalog', 'download'], ['plugins', 'plug']]; // payloads.seg.<id>

let root, seg, body, cur = 'installed', items = null, master = true, seq = 0;

export const isPlugin = (p) => /\.plugin$/i.test(p.name || '');

export const payloads = {
  items: () => items || [],
  master: () => master,
  set(list) { items = list.filter((p) => !isPlugin(p)); render(); },
  byId: (id) => (items || []).find((p) => p.id === id),
  replace(item) {
    if (!item || !items) return;
    items = items.map((p) => (p.id === item.id ? { ...p, ...item } : p));
    render();
  },
  reload: () => load(true),
};

export const where = (p) => (p.location && p.location !== 'internal' ? p.location.toUpperCase().replace('USB', 'USB ') : t('payloads.internal'));

function sub(p) {
  return [where(p), p.size != null ? fmtBytes(p.size) : null, p.autostart ? t('payloads.seg.autostart') : null, p.catalog && p.catalog.version ? 'v' + p.catalog.version : null]
    .filter(Boolean).join(' · ');
}

// Run answers 202 {starting:true}; the end arrives as SSE changed{payloads} (and a TV toast).
export async function runStop(p, run) {
  const prev = { ...p };
  payloads.replace({ id: p.id, running: run, pending: true });
  try {
    const item = await withApproval(() => post(`/payloads/${p.id}/${run ? 'run' : 'stop'}`), run ? t('payloads.reason.run') : undefined);
    payloads.replace({ ...(item || { id: p.id, running: run }), pending: false });
    if (item && item.starting) setTimeout(() => payloads.reload(), 4000); // in case the event is missed
    else toast(t(run ? 'payloads.started' : 'payloads.stopped', { name: p.name }), 'ok');
  } catch (e) {
    payloads.replace({ ...prev, pending: false });
    toastErr(e);
  }
}

export async function setAuto(p, fields) {
  const prev = items;
  items = items.map((x) => (x.id === p.id ? { ...x, ...fields } : x));
  render();
  try {
    // Turning autostart on needs a PIN or a TV approval, like the Toolbox row.
    const d = await withApproval(() => patch(`/payloads/${p.id}`, fields), t('payloads.reason.autostart'));
    if (d && d.items) { master = d.autostart_enabled !== false; payloads.set(d.items); }
  } catch (e) { items = prev; render(); toastErr(e); }
}

// Small sheet: - [N s] + with a few quick picks; the API takes 0..300 s.
export async function pickDelay(p) {
  let v = p.delay || 0;
  const out = h('output', { class: 'n', 'aria-live': 'polite' });
  const minus = h('button', { class: 'btn tonal icon lg', type: 'button', 'aria-label': t('payloads.delay.shorter'), onclick: () => set(v - 1) }, icon('minus'));
  const plus = h('button', { class: 'btn tonal icon lg', type: 'button', 'aria-label': t('payloads.delay.longer'), onclick: () => set(v + 1) }, icon('plus'));
  const quick = [0, 5, 10, 15, 30, 60].map((s) => h('button', { class: 'chip', type: 'button', 'data-s': s, onclick: () => set(s) }, s ? t('units.s', { n: s }) : t('payloads.delay.none')));
  function set(n) {
    v = Math.max(0, Math.min(300, n));
    out.textContent = t('units.s', { n: v });
    minus.disabled = v <= 0;
    plus.disabled = v >= 300;
    for (const c of quick) c.setAttribute('aria-selected', String(+c.dataset.s === v));
  }
  set(v);
  const body = h('div', { class: 'delay' }, h('div', { class: 'step' }, minus, out, plus), h('div', { class: 'quick' }, quick));
  const ok = await openSheet({ title: t('payloads.delay'), text: t('payloads.delay.text', { name: p.name }), body, dismiss: false,
    actions: [{ label: t('common.save'), cls: 'primary', value: true }, { label: t('common.cancel'), cls: 'outline', value: false }] });
  if (ok && v !== (p.delay || 0)) setAuto(p, { delay: v });
}

export async function unAuto(p) {
  if (await confirmSheet({ title: t('payloads.unauto.title', { name: p.name }), text: t('payloads.unauto.text'), ok: t('common.remove'), danger: true })) setAuto(p, { autostart: false });
}

export async function remove(p) {
  const ok = await confirmSheet({ title: t('payloads.delete.title', { name: p.name }), text: (p.running ? t('payloads.delete.running') + ' ' : '') + t('payloads.delete.text'), ok: t('common.delete'), danger: true });
  if (!ok) return;
  const prev = items;
  items = items.filter((x) => x.id !== p.id);
  render();
  try { await withApproval(() => del(`/payloads/${p.id}`)); toast(t('payloads.deleted', { name: p.name }), 'ok'); }
  catch (e) { items = prev; render(); toastErr(e); }
}

async function menu(p) {
  const v = await actionSheet({ title: p.name, text: sub(p), items: [
    p.running ? { label: t('payloads.stop'), icon: 'stop', value: 'stop' } : { label: t('payloads.run_now'), icon: 'play', value: 'run' },
    { label: p.autostart ? t('payloads.unauto') : t('payloads.auto'), icon: 'sparkles', value: 'auto', sub: t('payloads.auto.sub') },
    p.autostart ? { label: t('payloads.delay'), icon: 'clock', value: 'delay', end: h('span', { class: 'muted', text: t('units.s', { n: p.delay || 0 }) }) } : null,
    p.removable ? { label: t('common.delete'), icon: 'trash', value: 'delete', danger: true } : { label: t('payloads.on_usb'), icon: 'usb', value: null, disabled: true },
  ] });
  if (v === 'run' || v === 'stop') runStop(p, v === 'run');
  else if (v === 'auto') setAuto(p, { autostart: !p.autostart });
  else if (v === 'delay') pickDelay(p);
  else if (v === 'delete') remove(p);
}

function runButton(p) {
  if (p.pending || p.starting) return h('span', { class: 'pill' }, p.running || p.starting ? t('payloads.starting') : t('payloads.stopping'));
  return h('button', { class: 'btn sm ' + (p.running ? 'outline' : 'primary'), type: 'button', 'aria-label': t(p.running ? 'payloads.stop.aria' : 'payloads.run.aria', { name: p.name }),
    onclick: (e) => { e.stopPropagation(); runStop(p, !p.running); } }, icon(p.running ? 'stop' : 'play'), h('span', { class: 'lbl', text: p.running ? t('payloads.stop') : t('payloads.run') }));
}

function installedView() {
  const list = items || [];
  return [
    uploadCard(),
    // Games live in their own view; say so right here, where people look first.
    h('div', { class: 'list linkrow' }, row({ ic: 'pad', t: t('payloads.games.row'), s: t('payloads.games.row.sub'), tap: () => go('payloads', 'games'), end: icon('chev', 'i chev') })),
    sectionLabel(t('payloads.on_console', { n: list.length })),
    list.length ? h('div', { class: 'list' }, list.map((p) => row({
      ic: p.location && p.location !== 'internal' ? 'usb' : 'file', t: p.name, s: sub(p), tap: () => menu(p),
      attrs: { 'data-id': p.id },
      end: [p.running && !p.pending ? h('span', { class: 'dot on', title: t('common.running') }) : null, runButton(p)],
    }))) : h('div', { class: 'list' }, empty('box', t('payloads.empty'), t('payloads.empty.text', { folder: '/data/lumen/payloads' }))),
  ];
}

function render() {
  if (!body) return;
  seg.set(cur);
  if (cur === 'catalog' || cur === 'plugins' || cur === 'games' || !items) return; // those views own their body
  const view = cur === 'autostart' ? autostartView(items) : installedView();
  clear(body, h('div', { class: 'pg', style: { animation: 'none' } }, view));
}

async function load(quiet) {
  const mine = ++seq;
  if (!items && !quiet) clear(body, h('div', null, h('div', { class: 'sk', style: { height: '9.375rem', borderRadius: '.875rem', marginBottom: '1.5rem' } }), skeletonRows(4, false)));
  try {
    const d = await get('/payloads');
    if (mine !== seq) return;
    const list = (d.items || []).filter((p) => !isPlugin(p)); // .plugin files live in the Plugins tab
    const same = items && body.firstChild && JSON.stringify(list) === JSON.stringify(items) && master === (d.autostart_enabled !== false);
    items = list;
    master = d.autostart_enabled !== false;
    if (!same) render(); // unchanged: keep the drawn rows, nothing flickers
  } catch (e) {
    if (mine !== seq) return;
    if (!items) clear(body, errorState(e, () => load()));
    else if (!quiet) toastErr(e);
  }
}

function show(next, dir) {
  const want = SEGS.some(([s]) => s === next) ? next : 'installed';
  // Back on this tab with the same view: keep what is drawn (no flash), only refresh the list quietly.
  if (dir === 'tab' && want === cur && body.firstChild) { if (items && (cur === 'installed' || cur === 'autostart')) load(true); return; }
  cur = want;
  seg.set(cur);
  const pg = h('div', { class: 'pg' });
  clear(body, pg);
  if (cur === 'catalog') return catalogView(pg);
  if (cur === 'plugins') return pluginsView(pg);
  if (cur === 'games') return pg.append(packagesSection(), imagesSection());
  if (items) render(); else load();
  if (items) load(true);
}

const refetch = debounce(() => { if (root.classList.contains('on') && (cur === 'installed' || cur === 'autostart')) load(true); }, 300);

export default {
  id: 'payloads', icon: 'box',
  mount(el) {
    root = el;
    seg = segmented({ label: t('payloads.views'), value: cur, items: SEGS.map(([id, ic]) => ({ id, label: t('payloads.seg.' + id), icon: ic })), onChange: (id) => go('payloads', id) });
    body = h('div', { class: 'stage' });
    clear(el, pageHead({ title: t('tab.payloads'), sub: t('payloads.sub') }), seg, body);
    on('changed', (d) => { if (d.domain === 'payloads') refetch(); });
    on('resync', refetch);
  },
  route(rest, dir) { show(rest[0], dir); },
};
