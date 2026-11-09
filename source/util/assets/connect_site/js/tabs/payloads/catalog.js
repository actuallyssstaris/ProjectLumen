// Payload catalog: browse the sources, install/update with live progress (SSE "payload").
import { h, icon, clear, row, skeletonRows, errorState, empty } from '../../ui/dom.js';
import { get, post, del, enc } from '../../api.js';
import { on } from '../../sse.js';
import { store } from '../../store.js';
import { toast, toastErr } from '../../ui/toast.js';
import { confirmSheet, openSheet, actionSheet, promptSheet } from '../../ui/sheet.js';
import { withApproval } from '../../ui/approve.js';
import { payloads } from '../payloads.js';
import { t, has, fmtPct } from '../../i18n.js';

let host = null, data = null, query = '', task = null, poll = 0, listEl = null, taskEl = null, refreshing = false, seen = null;

const phase = (p) => t(has('catalog.phase.' + p) ? 'catalog.phase.' + p : 'catalog.phase.working'); // start, download, verify, install, cleanup
// catalog.err.<error>, else the update job's text for it (jobs.err.*)
const errText = (tk) => (!tk.error ? t('common.failed') : has('catalog.err.' + tk.error) ? t('catalog.err.' + tk.error)
  : has('jobs.err.' + tk.error) ? t('jobs.err.' + tk.error) : t('common.failed_with', { error: tk.error }));

function paintTask() {
  if (!taskEl) return;
  const running = task && task.state === 'running';
  if (running) seen = task.task_id;
  // A finished job shows only if this page saw it run (not an old result from before).
  if (!task || task.state === 'idle' || (!running && seen !== task.task_id)) { taskEl.replaceChildren(); return; }
  const f = task.total ? task.completed / task.total : (task.progress || 0) / 100;
  const item = data && data.items.find((i) => i.id === task.item);
  taskEl.replaceChildren(h('div', { class: 'up', style: { marginBottom: '1rem' } },
    h('div', { class: 'top' }, h('span', { class: 'ic' }, icon(running ? 'download' : task.state === 'ok' ? 'check' : 'alert')),
      h('div', { class: 'tx' }, h('p', { class: 't ell', text: (item && item.name) || task.item || t('payloads.seg.catalog') }),
        h('p', { class: 'muted', style: { fontSize: '.875rem' }, text: running ? t('catalog.progress', { phase: phase(task.phase), pct: fmtPct(f) }) : task.state === 'ok' ? (task.item ? t('common.installed') : t('catalog.refreshed')) : errText(task) })),
      running ? h('button', { class: 'btn ghost sm', type: 'button', onclick: cancel }, icon('x'), t('common.cancel')) : null),
    running ? h('div', { class: 'prog' + (f ? '' : ' ind') }, h('i', { style: { transform: `scaleX(${f})` } })) : null));
}

function onTask(tk) {
  const was = task && task.state;
  task = tk;
  paintTask();
  if (data && was !== (tk && tk.state)) paintList();
  if (tk && tk.state !== 'running') {
    clearInterval(poll);
    if (was === 'running') {
      if (tk.state === 'ok') { toast(refreshing ? t('catalog.refreshed') : t('catalog.installed'), 'ok'); if (!refreshing) payloads.reload(); load(true); }
      else toast(errText(tk), 'err', 4200);
      refreshing = false;
    }
  }
}

// Progress comes as SSE `task`; poll only while the event stream is down.
function watch(id) {
  clearInterval(poll);
  poll = setInterval(async () => {
    if (store.get('conn') === 'online') return;
    try { onTask(await get(`/catalog/tasks/${enc(id)}`)); } catch (e) { if (e.status === 404) clearInterval(poll); }
  }, 1500);
}

async function cancel() {
  if (!task) return;
  try { onTask(await del(`/catalog/tasks/${enc(task.task_id)}`)); } catch (e) { toastErr(e); }
}

async function install(it) {
  if (task && task.state === 'running') return toast(t('catalog.one_at_a_time'));
  const ok = await confirmSheet({ title: t(it.update ? 'catalog.update.title' : 'catalog.install.title', { name: it.name }),
    text: t('catalog.install.text', { version: it.version || '?', source: sourceName(it.source) }), ok: it.update ? t('common.update') : t('common.install') });
  if (!ok) return;
  try {
    refreshing = false;
    const tk = await withApproval(() => post(`/catalog/${enc(it.source)}/${enc(it.id)}/install`, it.installed ? { replace: true } : {}));
    onTask(tk && tk.state ? tk : { task_id: tk && tk.task_id, state: 'running', phase: 'start', item: it.id, progress: 0 });
    if (task.task_id != null) watch(task.task_id);
  } catch (e) { toastErr(e); }
}

const sourceName = (id) => ((data && data.sources.find((s) => s.id === id)) || {}).name || id;

function details(it) {
  const facts = [[t('apps.f.version'), it.version], [t('catalog.category'), it.category], [t('catalog.updated'), it.updated], [t('catalog.source'), sourceName(it.source)]].filter(([, v]) => v);
  openSheet({ title: it.name, text: it.description, dismiss: false,
    body: h('div', { class: 'list kv' }, facts.map(([k, v]) => row({ t: k, end: h('span', { class: 'v', text: v }) }))),
    actions: it.insecure || it.unsupported ? [{ label: t('common.close'), value: false }]
      : [{ label: it.installed && !it.update ? t('catalog.install_again') : it.update ? t('common.update') : t('common.install'), cls: 'primary', onclick: (c) => { c(true); install(it); } }, { label: t('common.close'), value: false }] });
}

function itemRow(it) {
  let end;
  if (task && task.state === 'running' && task.item === it.id) end = h('span', { class: 'pill' }, t('catalog.phase.install'));
  else if (it.insecure || it.unsupported) end = h('span', { class: 'pill', title: it.insecure ? t('catalog.insecure.tip') : t('catalog.unsupported.tip') }, it.insecure ? t('catalog.insecure') : t('catalog.unsupported'));
  else if (it.update) end = h('button', { class: 'btn sm primary', type: 'button', onclick: () => install(it) }, t('common.update'));
  else if (it.installed) end = h('span', { class: 'pill ok' }, icon('check'), t('common.installed'));
  else end = h('button', { class: 'btn sm outline', type: 'button', onclick: () => install(it) }, icon('download'), t('common.install'));
  const ver = it.version && (it.update && it.installed_version ? `v${it.installed_version} → ${it.version}` : 'v' + it.version);
  return row({ t: it.name, s: [ver, it.category, sourceName(it.source)].filter(Boolean).join(' · '), d: it.description, tap: () => details(it), end });
}

function paintList() {
  if (!listEl) return;
  const q = query.trim().toLowerCase();
  const items = data.items.filter((i) => !q || (i.name + ' ' + (i.description || '') + ' ' + (i.category || '')).toLowerCase().includes(q));
  listEl.replaceChildren(items.length ? h('div', { class: 'list' }, items.map(itemRow))
    : h('div', { class: 'list' }, empty('search', q ? t('common.no_matches') : t('catalog.empty'), q ? t('catalog.empty.query', { q: query }) : t('catalog.empty.text'))));
}

// 202 {task}: the download runs on the console; the end comes as SSE `task`.
async function refresh(btn) {
  if (task && task.state === 'running') return toast(t('catalog.wait'));
  btn.disabled = true;
  try {
    refreshing = true;
    const tk = await post('/catalog/refresh', {});
    onTask(tk && tk.state ? tk : { task_id: tk && tk.task_id, state: 'running', phase: 'download', item: '', progress: 0 });
    if (task.task_id != null) watch(task.task_id);
  } catch (e) { refreshing = false; toastErr(e); } finally { btn.disabled = false; }
}

function paintAll() {
  const search = h('input', { class: 'field', type: 'search', placeholder: t('catalog.search'), 'aria-label': t('catalog.search'), value: query,
    oninput: () => { query = search.value; paintList(); } });
  const rb = h('button', { class: 'btn outline', type: 'button', onclick: () => refresh(rb) }, icon('refresh'), t('common.refresh'));
  const sb = h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('catalog.sources'), title: t('catalog.sources'), onclick: sources }, icon('link'));
  taskEl = h('div');
  listEl = h('div');
  clear(host, h('div', { class: 'logbar' }, search, rb, sb), taskEl, listEl);
  paintList();
  onTask(data.task || task);
  if (task && task.state === 'running' && task.task_id) watch(task.task_id);
}

// Sources: the Toolbox's catalog settings (add needs https; built-in ones stay).
function setData(d) { if (d && d.items) { data = d; paintList(); } }

async function sources() {
  const v = await actionSheet({ title: t('catalog.sources'), text: t('catalog.sources.text'), items: [
    ...data.sources.map((s) => ({ label: s.name || s.url, sub: (s.builtin ? t('catalog.builtin') + ' · ' : '') + (s.url || ''), icon: s.builtin ? 'lock' : 'trash', value: s.builtin ? null : s.id, disabled: s.builtin })),
    { label: t('catalog.add'), icon: 'plusbox', value: '+' },
  ] });
  if (v === '+') return addSource();
  const s = v && data.sources.find((x) => x.id === v);
  if (!s || !(await confirmSheet({ title: s.name ? t('catalog.remove.title', { name: s.name }) : t('catalog.remove.this'), text: t('catalog.remove.text'), ok: t('common.remove'), danger: true }))) return;
  try { setData(await withApproval(() => del(`/catalog/sources/${enc(s.id)}`))); toast(t('catalog.removed'), 'ok'); } catch (e) { toastErr(e); }
}

async function addSource() {
  const url = await promptSheet({ title: t('catalog.add'), text: t('catalog.add.text'), placeholder: 'https://', ok: t('catalog.add.ok'),
    validate: (u) => (/^https:\/\/[^\s/]+\.[^\s]+$/i.test(u.trim()) ? '' : t('catalog.add.invalid')) });
  if (!url) return;
  try {
    setData(await withApproval(() => post('/catalog/sources', { url: url.trim() })));
    toast(t('catalog.added'), 'ok');
    const rb = host.querySelector('.logbar .btn');
    if (rb) refresh(rb);
  } catch (e) { toastErr(e); }
}

async function load(quiet) {
  if (!quiet) clear(host, skeletonRows(6, false));
  try {
    data = await get('/catalog');
  } catch (e) {
    if (!quiet) clear(host, errorState(e, () => load()));
    return;
  }
  if (!host.isConnected) return;
  if (listEl && listEl.isConnected) { paintList(); onTask(data.task || task); } else paintAll();
}

on('task', (tk) => { if (host && host.isConnected) onTask(tk); else task = tk; });

export function catalogView(el) {
  host = el;
  listEl = null;
  if (data) { paintAll(); load(true); } else load(false);
}
