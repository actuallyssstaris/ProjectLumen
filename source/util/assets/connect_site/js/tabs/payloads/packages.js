// Packages (PKG) under Payloads > Installed: the .pkg files the Aniketos button's "Install packages" lists,
// upload (streamed, no cap), install, install from a link (SSE `install` task) and delete (docs/remote-api.md "Packages").
import { h, icon, clear, row, skeletonRows, errorState, empty, debounce } from '../../ui/dom.js';
import { t, has, fmtBytes, fmtPct } from '../../i18n.js';
import { sectionLabel, mainSwitch, setSwitch, thumb } from '../../ui/kit.js';
import { get, post, del } from '../../api.js';
import { on } from '../../sse.js';
import { toast, toastErr } from '../../ui/toast.js';
import { actionSheet, confirmSheet, openSheet } from '../../ui/sheet.js';
import { withApproval } from '../../ui/approve.js';
import { bigUploadCard } from './bigupload.js';
import { prependPlatform } from '../../ui/platform.js';

let box = null, head, card, taskBox, listBox, items = null, free = null, task = null, loading = false;
const started = new Map(); // package id -> time the install started (pill for a while)

export const freeBytes = () => free;

export const place = (loc) => (!loc || loc === 'internal' ? t('payloads.internal') : /^usb\d$/.test(loc) ? 'USB ' + (Number(loc.slice(3)) + 1)
  : /^ext\d$/.test(loc) ? t('pkg.extended') + (loc === 'ext1' ? ' 2' : '') : loc.toUpperCase());

// pkg.task.<error>: no_space, not_pkg, network, tls, clock, not_found, io, installer_unavailable, shellui_unavailable, shellui_timeout
const taskErr = (e) => (has('pkg.task.' + e) ? t('pkg.task.' + e) : '');
const ERR = { installer_unavailable: taskErr('installer_unavailable'), not_removable: t('pkg.err.not_removable'),
  not_found: t('pkg.err.not_found'), busy: t('pkg.err.busy'), invalid_url: t('pkg.err.invalid_url') };
const refused = (code) => (code ? t('pkg.refused.code', { code }) : t('errors.install_failed'));
function fail(e) {
  if (e.code === 'install_failed') { const c = /0x[0-9a-f]+/i.exec(e.message || ''); e.message = refused(c && c[0]); }
  else if (ERR[e.code]) e.message = ERR[e.code];
  toastErr(e);
  if (e.code === 'not_found') load();
}

const sub = (p) => [p.title_id, p.version].filter(Boolean).join(' · ') || t('pkg.unreadable');
const detailLine = (p) => [p.name, place(p.location), fmtBytes(p.size)].join(' · ');

async function install(p) {
  try {
    await withApproval(() => post('/packages/install', { id: p.id }), t('pkg.reason.install'));
    started.set(p.id, Date.now());
    paintList();
    toast(t('pkg.installing', { name: p.title || p.name }), 'ok', 4800);
  } catch (e) { fail(e); }
}

async function remove(p) {
  const ok = await confirmSheet({ title: t('payloads.delete.title', { name: p.name }), text: t('pkg.delete.text'), ok: t('common.delete'), danger: true });
  if (!ok) return;
  const prev = items;
  items = items.filter((x) => x.id !== p.id);
  paintList();
  try { await withApproval(() => del(`/packages/${p.id}`)); toast(t('payloads.deleted', { name: p.name }), 'ok'); }
  catch (e) { items = prev; paintList(); fail(e); }
}

async function menu(p) {
  const v = await actionSheet({ title: p.title || p.name, text: [p.content_id, p.folder + '/' + p.name].filter(Boolean).join(' · '), items: [
    { label: t('common.install'), icon: 'download', value: 'install', sub: t('pkg.install.sub') },
    p.removable ? { label: t('pkg.delete_file'), icon: 'trash', value: 'delete', danger: true } : { label: t('pkg.on_drive'), icon: 'usb', value: null, disabled: true },
  ] });
  if (v === 'install') install(p);
  else if (v === 'delete') remove(p);
}

function pkgRow(p) {
  const on = started.has(p.id) && Date.now() - started.get(p.id) < 60000;
  const r = row({
    lead: thumb(p.icon, 'package'), t: p.title || p.name, s: sub(p), d: detailLine(p), tap: () => menu(p), attrs: { 'data-id': p.id },
    end: on ? h('span', { class: 'pill ok' }, icon('check'), t('pkg.started'))
      : h('button', { class: 'btn sm primary', type: 'button', 'aria-label': t('pkg.install.aria', { name: p.title || p.name }), onclick: (e) => { e.stopPropagation(); install(p); } },
        icon('download'), h('span', { class: 'lbl', text: t('common.install') })),
  });
  prependPlatform(r.querySelector('.s'), p.platform);
  return r;
}

function paintHead() {
  head.textContent = [t('pkg.title'), items ? items.length : '', free != null ? t('saves.free', { size: fmtBytes(free) }) : ''].filter((x) => x !== '').join(' · ');
}

function paintList() {
  paintHead();
  if (!items) return;
  clear(listBox, items.length ? h('div', { class: 'list' }, items.map(pkgRow))
    : h('div', { class: 'list' }, empty('package', t('pkg.empty'), t('pkg.empty.text', { folder: '/data/pkg' }))));
}

// --- install from a link -----------------------------------------------------------

const busyStates = new Set(['downloading', 'installing']);
const taskText = (st) => (has('pkg.state.' + st) ? t('pkg.state.' + st, { folder: '/data/pkg' }) : st); // downloading, installing, started, downloaded, failed, cancelled

function paintTask() {
  if (!task) { taskBox.hidden = true; taskBox.replaceChildren(); return; }
  const tk = task, busy = busyStates.has(tk.state);
  const f = tk.total ? Math.min(1, tk.received / tk.total) : null;
  const text = tk.state === 'failed' ? taskErr(tk.error) || (/^0x/i.test(tk.error || '') ? refused(tk.error) : t('common.failed_with', { error: tk.error || t('common.unknown_error') }))
    : tk.state === 'downloading' ? [tk.total ? t('common.of', { done: fmtBytes(tk.received || 0), total: fmtBytes(tk.total) }) : fmtBytes(tk.received || 0), f != null ? fmtPct(Math.floor(f * 100) / 100) : ''].filter(Boolean).join(' · ')
      : taskText(tk.state);
  const ok = tk.state === 'started' || tk.state === 'downloaded';
  taskBox.hidden = false;
  clear(taskBox, h('div', { class: 'up' },
    h('div', { class: 'top' }, h('span', { class: 'ic' }, icon(busy ? 'clouddl' : ok ? 'check' : tk.state === 'failed' ? 'alert' : 'x')),
      h('div', { class: 'tx' }, h('p', { class: 't ell', text: tk.name || t('common.download') }),
        h('p', { class: 'muted' + (tk.state === 'failed' ? ' hint err' : ''), style: { fontSize: '.875rem', marginTop: '2px' }, text: (busy && tk.state !== 'downloading' ? taskText(tk.state) + ' · ' : '') + text }))),
    busy ? h('div', { class: 'prog' + (f == null || tk.state === 'installing' ? ' ind' : '') }, h('i', { style: f != null && tk.state === 'downloading' ? { transform: `scaleX(${f})` } : null })) : null,
    h('div', { class: 'acts' }, busy
      ? h('button', { class: 'btn ghost sm', type: 'button', onclick: cancelTask }, icon('x'), t('common.cancel'))
      : h('button', { class: 'btn ghost sm', type: 'button', onclick: () => { task = null; paintTask(); } }, t('common.close')))));
}

async function cancelTask() {
  if (!task) return;
  try { task = { ...task, ...(await del(`/packages/tasks/${task.task}`)) }; paintTask(); }
  catch (e) { if (e.code === 'not_running') { try { task = await get(`/packages/tasks/${task.task}`); paintTask(); } catch { /* keep */ } } else toastErr(e); }
}

async function fromLink() {
  const input = h('input', { class: 'field', type: 'url', inputmode: 'url', placeholder: 'https://example.com/Game.pkg', autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false', autofocus: true });
  const hint = h('p', { class: 'hint', text: t('pkg.link.hint', { folder: '/data/pkg' }) });
  let inst = true;
  const sw = mainSwitch({ label: t('pkg.link.install'), sub: t('pkg.link.install.sub', { folder: '/data/pkg' }), on: inst, onToggle: (next, b) => { inst = next; setSwitch(b, next); } });
  sw.style.margin = '1rem 0 0';
  const valid = () => { try { const u = new URL(input.value.trim()); return /^https?:$/.test(u.protocol) && !!u.hostname; } catch { return false; } };
  const check = () => { const ok = valid(); hint.textContent = ok ? t('pkg.link.hint', { folder: '/data/pkg' }) : t('pkg.link.invalid'); hint.classList.toggle('err', !ok); input.classList.toggle('bad', !ok); return ok; };
  const form = h('form', null, input, hint, sw);
  const url = await openSheet({ title: t('pkg.link'), text: t('pkg.link.text'), body: form, actions: [
    { label: t('common.download'), icon: 'clouddl', cls: 'primary', onclick: (close) => { if (check()) close(input.value.trim()); } },
    { label: t('common.cancel'), cls: 'outline', value: undefined }],
  onOpen: (close) => { form.onsubmit = (e) => { e.preventDefault(); if (check()) close(input.value.trim()); }; input.addEventListener('input', () => { if (input.classList.contains('bad')) check(); }); } });
  if (!url) return;
  try {
    task = await withApproval(() => post('/packages/install-url', { url, install: inst }), t('pkg.reason.link'));
    paintTask();
  } catch (e) { fail(e); }
}

on('install', (d) => {
  if (d.task != null) {
    const was = task;
    task = d;
    if (box) paintTask();
    if (was && was.task === d.task && busyStates.has(was.state) && !busyStates.has(d.state)) {
      if (d.state === 'failed') toast(d.name + ': ' + (taskErr(d.error) || d.error || t('common.failed')), 'err', 4800);
      else if (d.state !== 'cancelled') toast(d.state === 'started' ? t('pkg.installing', { name: d.name }) : t('pkg.downloaded', { name: d.name }), 'ok', 4200);
    }
    if (d.id && !busyStates.has(d.state)) load();
  } else if (d.id && d.state === 'started') { started.set(d.id, Date.now()); if (box) paintList(); }
});

// --- load / view ---------------------------------------------------------------------

export async function load() {
  if (loading || !box) return;
  loading = true;
  if (!items) clear(listBox, skeletonRows(3, false));
  try {
    const d = await get('/packages');
    items = d.items || [];
    free = d.free_bytes != null ? d.free_bytes : null;
    paintList();
    card.repaint();
  } catch (e) { if (!items) clear(listBox, errorState(e, load)); else toastErr(e); } finally { loading = false; }
}

const refetch = debounce(() => { if (box && box.isConnected) load(); }, 400);
on('changed', (d) => { if (d.domain === 'packages') refetch(); });
on('resync', refetch);

// One element kept across redraws of the Installed view (upload progress survives).
export function packagesSection() {
  if (!box) {
    head = sectionLabel(t('pkg.title'));
    card = bigUploadCard({ key: 'pkg', ic: 'package', title: t('pkg.upload'), path: '/packages/upload', exts: ['pkg'], accept: '.pkg',
      reason: t('pkg.reason.upload'),
      tip: () => (free != null ? t('pkg.upload.tip.free', { folder: '/data/pkg', free: fmtBytes(free) }) : t('pkg.upload.tip', { folder: '/data/pkg' })),
      free: () => free,
      exists: (f) => (items || []).some((p) => p.folder === '/data/pkg' && p.name === f.name),
      check: async (f) => { const b = new Uint8Array(await f.slice(0, 4).arrayBuffer()); return b[0] === 0x7f && ((b[1] === 0x43 && b[2] === 0x4e && b[3] === 0x54) || (b[1] === 0x46 && b[2] === 0x49 && b[3] === 0x48)) ? '' : t('errors.not_pkg'); },
      done: (item) => (item.id ? h('button', { class: 'btn primary', type: 'button', onclick: () => install(item) }, icon('download'), t('install.now')) : null),
      after: () => load() });
    taskBox = h('div', { class: 'section', hidden: true });
    listBox = h('div', { class: 'section' });
    box = h('div', { class: 'section pkgs' }, head, card,
      h('div', { class: 'list linkrow' }, row({ ic: 'clouddl', t: t('pkg.link'), s: t('pkg.link.sub'), tap: fromLink, end: icon('chev', 'i chev') })),
      taskBox, listBox);
  }
  if (!items) load();
  return box;
}
