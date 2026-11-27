// AniketosHEN update, launcher setup and cheat download: jobs util runs; progress comes as SSE `update` / `launcher` / `cheats`.
// One card per job (Toolbox, the Console hero's update button) and a sheet for the Toolbox rows that start them on the TV.
import { h, icon, clear } from './dom.js';
import { t, has, fmtBytes, fmtPct, fmtSpan } from '../i18n.js';
import { get, post, del, enc } from '../api.js';
import { on } from '../sse.js';
import { store } from '../store.js';
import { toast, toastErr } from './toast.js';
import { confirmSheet, openSheet } from './sheet.js';
import { withApproval } from './approve.js';

const state = { update: null, launcher: null, cheats: null };
const subs = new Set();
let poll = 0;

// jobs.err.<error>: network, tls, hash, elf, space, io, protocol, cancelled
const errText = (s) => (s.error && has('jobs.err.' + s.error) ? t('jobs.err.' + s.error) : s.error ? t('common.failed_with', { error: s.error }) : t('common.failed'));
const running = (s) => !!s && s.state === 'running';
const pct = (s) => (s.total ? s.completed / s.total : s.progress >= 0 ? s.progress / 100 : 0);

function set(kind, s) {
  const was = state[kind];
  state[kind] = s;
  if (running(was) && s && !running(s) && was.task_id === s.task_id) {
    if (s.state === 'ok') toast(kind === 'cheats' ? t('jobs.cheats.done') : kind === 'launcher' ? t('jobs.launcher.done') : s.downloaded ? t('jobs.update.downloaded') : s.newer ? t('jobs.update.available', { version: s.version }) : t('jobs.update.latest'), 'ok', 4200);
    else toast(errText(s), 'err', 4200);
  }
  for (const fn of subs) fn();
  watch();
}

async function load() {
  try { set('update', await get('/update')); } catch { /* the card shows what it has */ }
  try { set('launcher', await get('/launcher')); } catch { /* same */ }
  try { set('cheats', await get('/cheats/sync')); } catch { /* same */ }
}

// Progress comes as SSE; poll only while the event stream is down and a job runs.
function watch() {
  clearInterval(poll);
  if (!running(state.update) && !running(state.launcher) && !running(state.cheats)) return;
  poll = setInterval(() => { if (store.get('conn') !== 'online') load(); }, 1500);
}

on('update', (d) => set('update', d));
on('launcher', (d) => set('launcher', d));
on('cheats', (d) => set('cheats', d));
on('resync', load);
let loaded = null;
const ensure = () => (loaded = loaded || load());

async function start(kind, what) {
  try {
    if (kind === 'cheats') set('cheats', await post('/cheats/sync'));
    else if (kind === 'launcher') set('launcher', await withApproval(() => post('/launcher/install')));
    else if (what === 'download') set('update', await withApproval(() => post('/update/download')));
    else set('update', await post('/update/check'));
  } catch (e) {
    if (e.code === 'busy') { toast(t('jobs.already')); load(); } else toastErr(e);
  }
}

async function cancel(kind) {
  const s = state[kind];
  if (!running(s)) return;
  const path = kind === 'cheats' ? '/cheats/sync/tasks/' : kind === 'launcher' ? '/launcher/tasks/' : '/update/tasks/';
  try { set(kind, await del(path + enc(s.task_id))); } catch (e) { toastErr(e); }
}

async function restart() {
  const ok = await confirmSheet({ title: t('jobs.restart.title'), danger: true, ok: t('jobs.restart.ok'), text: t('jobs.restart.text') });
  if (!ok) return;
  try { await withApproval(() => post('/system/power', { action: 'reboot', confirm: true })); toast(t('jobs.restart.toast'), 'ok'); } catch (e) { toastErr(e); }
}

const confirmCheats = () => confirmSheet({ title: t('jobs.cheats.confirm.title'), ok: t('common.download'), text: t('jobs.cheats.confirm.text') });

async function downloadCheats() { if (await confirmCheats()) start('cheats'); }

const btn = (label, ic, onclick, cls = 'outline') => h('button', { class: 'btn sm ' + cls, type: 'button', onclick }, icon(ic), label);

// The update card: state in a word (st), the installed -> new version, a bar while it runs.
// mode: '' no progress, 'ind' checking (the icon turns), 'dl' downloading (the arrow bobs, big %).
const phase = (p) => t('jobs.phase.' + (['start', 'check', 'download', 'verify', 'save', 'run', 'cancel'].includes(p) ? p : 'check'));

// Speed and time left from this task's progress samples (the API reports only the %).
const rate = { key: '', t: 0, b: 0 };
function speed(s, done, kind) {
  const now = Date.now(), key = kind + ':' + s.task_id;
  if (rate.key !== key || done < rate.b) Object.assign(rate, { key, t: now, b: done });
  const sec = (now - rate.t) / 1000, bps = (done - rate.b) / sec;
  if (sec < 1.5 || !(bps > 0) || done >= s.size) return '';
  const left = Math.ceil((s.size - done) / bps);
  return t('jobs.speed', { rate: fmtBytes(bps), left: t('time.left', { time: fmtSpan(left < 60 ? left : Math.ceil(left / 60) * 60) }) });
}

const checkedText = (ts) => ts ? new Date(ts * 1000).toLocaleString(undefined, { dateStyle: 'medium', timeStyle: 'short' }) : '';

function updateBody(s) {
  if (!s) return { st: 'run', mode: 'ind', ic: 'refresh', t: t('jobs.update.loading'), sub: t('jobs.update.loading.sub'), from: '' };
  const from = s.installed || '';
  const source = { eyebrow: t('jobs.update.title'), channel: s.channel || '', checked: checkedText(s.checked_at) };
  if (running(s)) {
    const dl = ['download', 'verify', 'save'].includes(s.phase);
    const f = dl ? pct(s) : 0, done = (s.size || 0) * f;
    const stop = btn(t('common.cancel'), 'x', () => cancel('update'), 'outline');
    stop.disabled = s.phase === 'cancel';
    return { ...source, st: 'run', mode: dl ? 'dl' : 'ind', ic: dl ? 'download' : 'refresh', t: dl ? t('jobs.update.downloading') : s.phase === 'cancel' ? t('jobs.update.cancelling') : t('jobs.update.checking'),
      from, to: dl ? s.version : '', sub: phase(s.phase), prog: f,
      amt: dl && s.size ? t('common.of', { done: fmtBytes(done), total: fmtBytes(s.size) }) : '', rate: s.phase === 'download' && s.size ? speed(s, done, 'update') : '', acts: [stop] };
  }
  const check = (cls) => btn(t('jobs.update.check'), 'refresh', () => start('update', 'check'), cls || 'outline');
  if (s.downloaded) return { ...source, st: 'ready', ic: 'restart', t: t('jobs.update.ready'), from, to: s.version, toLabel: t('jobs.update.after_restart'),
    sub: t('jobs.update.ready.sub'), d: s.summary, acts: [btn(t('jobs.restart.button'), 'restart', restart, 'primary')] };
  if (s.newer) return { ...source, st: 'new', ic: 'sparkles', t: t('jobs.update.new'), from, to: s.version,
    sub: s.size ? t('jobs.update.size', { size: fmtBytes(s.size) }) : '', d: s.summary, acts: [btn(t('common.download'), 'download', () => start('update', 'download'), 'primary'), check()] };
  if (s.state === 'error' && s.error === 'cancelled') return { ...source, st: 'idle', ic: 'x', t: t('jobs.cancelled'), from, sub: t('jobs.cancelled.sub'), acts: [check('primary')] };
  if (s.state === 'error') return { ...source, st: 'err', ic: 'alert', t: ['download', 'verify', 'save'].includes(s.phase) ? t('jobs.update.dl_failed') : t('jobs.update.check_failed'),
    from, sub: errText(s), acts: [check('primary')] };
  if (s.state === 'ok') return { ...source, st: 'ok', ic: 'check', t: t('jobs.update.ok'), from, sub: t('jobs.update.ok.sub'), d: s.summary, acts: [check()] };
  return { ...source, st: 'idle', ic: 'refresh', t: t('jobs.update.idle'), from, sub: t('jobs.update.idle.sub'), acts: [check('primary')] };
}

// Release notes: "- " lines become a list; long notes fold behind "Show more" (kept open across repaints).
let notesOpen = false;
function notesBox(text) {
  const lines = text.split('\n').map((l) => l.trim()).filter(Boolean);
  const body = h('div', { class: 'nb' });
  let ul = null;
  for (const l of lines) {
    const m = /^[-*•]\s+(.*)/.exec(l);
    if (!m) { ul = null; body.append(h('p', { text: l })); continue; }
    if (!ul) body.append(ul = h('ul'));
    ul.append(h('li', { text: m[1] }));
  }
  const long = lines.length > 4 || text.length > 260;
  const box = h('div', { class: 'notes' + (long && !notesOpen ? ' fold' : '') }, h('p', { class: 'k', text: t('jobs.notes') }), body);
  if (long) {
    const more = h('button', { class: 'more', type: 'button', 'aria-expanded': String(notesOpen), text: notesOpen ? t('jobs.notes.less') : t('jobs.notes.more'),
      onclick: () => {
        notesOpen = !notesOpen;
        box.classList.toggle('fold', !notesOpen);
        more.setAttribute('aria-expanded', String(notesOpen));
        more.textContent = notesOpen ? t('jobs.notes.less') : t('jobs.notes.more');
      } });
    box.append(more);
  }
  return box;
}

function updateCard(b) {
  const ver = (k, v, cls) => h('div', { class: 'v ' + cls }, h('span', { class: 'k', text: k }), h('span', { class: 'n', text: v }));
  const to = b.to && b.to !== b.from;
  const chips = [];
  if (b.channel) chips.push(h('span', { class: 'chip', text: b.channel[0].toUpperCase() + b.channel.slice(1) }));
  if (b.checked) chips.push(h('span', { class: 'chip', text: t('jobs.update.last_check', { when: b.checked }) }));
  return [
    h('div', { class: 'uh' }, h('span', { class: 'ubadge' }, icon(b.ic)),
      h('div', { class: 'tx' }, h('p', { class: 'eyebrow' }, h('span', { class: 'dot ' + b.st }), b.eyebrow || t('jobs.update.title')), h('p', { class: 't', text: b.t })),
      chips.length ? h('div', { class: 'chips' }, chips) : null),
    b.from || to ? h('div', { class: 'vers' }, b.from ? ver(t('common.installed'), b.from, 'old') : null,
      to ? [h('span', { class: 'arrow' }, icon('chev')), ver(b.toLabel || t('jobs.update.new_label'), b.to, 'to')] : null) : null,
    b.sub ? h('p', { class: 'sub', text: b.sub }) : null,
    b.d ? notesBox(b.d) : null,
    b.mode ? h('div', { class: 'run' + (b.mode === 'ind' ? ' ind' : '') },
      b.mode === 'dl' ? h('div', { class: 'meta' }, h('span', { class: 'pct' }),
        h('span', { class: 'amt' }, h('span', { class: 'a' }), h('span', { class: 'r' }))) : null,
      h('div', { class: 'bar' }, h('i'))) : null,
    b.acts && b.acts.length ? h('div', { class: 'acts' }, b.acts) : null];
}

// Progress ticks only move the numbers and the bar, so they glide instead of being rebuilt.
function setProg(el, b) {
  if (b.mode !== 'dl') return;
  const q = (sel) => el.querySelector(sel);
  q('.pct').textContent = fmtPct(b.prog);
  q('.amt .a').textContent = b.amt || ' ';
  q('.amt .r').textContent = b.rate || ' ';
  q('.bar i').style.transform = `scaleX(${b.prog})`;
}

function paintUpdate(el, b) {
  const sig = [b.st, b.mode, b.t, b.from, b.to, b.sub, b.d, b.eyebrow, b.channel, b.checked].join('\n');
  if (el.dataset.sig !== sig) {
    const was = el.dataset.sig;
    el.dataset.sig = sig;
    el.className = 'up upd ' + b.st + (b.mode ? ' ' + b.mode : '') + (was != null && was.split('\n', 2).join() !== [b.st, b.mode].join() ? ' in' : '');
    clear(el, updateCard(b));
  }
  setProg(el, b);
}

// Launcher setup: download the AniketosSetup payload, check it, run it once. Needs YouTube and a
// firmware Y2JB supports; the server reports both, so the card says what is missing.
const confirmLauncher = () => confirmSheet({ title: t('jobs.launcher.confirm.title'), ok: t('jobs.launcher.install'), danger: true, text: t('jobs.launcher.confirm.text') });

async function installLauncher() { if (await confirmLauncher()) start('launcher'); }

function launcherBody(s) {
  const source = { eyebrow: t('jobs.launcher.title') };
  if (!s) return { ...source, st: 'run', mode: 'ind', ic: 'refresh', t: t('jobs.launcher.loading'), sub: t('jobs.launcher.loading.sub'), from: '' };
  const from = s.installed || '';
  if (running(s)) {
    const dl = ['download', 'verify', 'save'].includes(s.phase);
    const f = dl ? pct(s) : 0, done = (s.size || 0) * f;
    const stop = btn(t('common.cancel'), 'x', () => cancel('launcher'), 'outline');
    stop.disabled = s.phase === 'cancel';
    return { ...source, st: 'run', mode: dl ? 'dl' : 'ind', ic: dl ? 'download' : 'refresh',
      t: dl ? t('jobs.launcher.downloading') : s.phase === 'run' ? t('jobs.launcher.running') : s.phase === 'cancel' ? t('jobs.launcher.cancelling') : t('jobs.launcher.preparing'),
      from, to: dl ? s.version : '', sub: phase(s.phase), prog: f,
      amt: dl && s.size ? t('common.of', { done: fmtBytes(done), total: fmtBytes(s.size) }) : '', rate: s.phase === 'download' && s.size ? speed(s, done, 'launcher') : '', acts: [stop] };
  }
  const installed = !!s.installed;
  const install = (cls) => btn(installed ? t('jobs.launcher.run_again') : t('jobs.launcher.install'), 'download', installLauncher, cls || 'primary');
  if (!installed) {
    if (!s.supported) return { ...source, st: 'err', ic: 'alert', t: t('jobs.launcher.unsupported'), from, sub: t('jobs.launcher.unsupported.sub') };
    if (!s.youtube) return { ...source, st: 'err', ic: 'alert', t: t('jobs.launcher.no_youtube'), from, sub: t('jobs.launcher.no_youtube.sub') };
  }
  if (s.state === 'error' && s.error === 'cancelled') return { ...source, st: 'idle', ic: 'x', t: t('jobs.cancelled'), from, sub: t('jobs.cancelled.sub'), acts: [install()] };
  if (s.state === 'error') return { ...source, st: 'err', ic: 'alert', t: t('jobs.launcher.failed'), from, sub: errText(s), acts: [install()] };
  if (s.state === 'ok' || installed) return { ...source, st: 'ok', ic: 'check', t: t('jobs.launcher.ok'), from: s.version || from, sub: t('jobs.launcher.ok.sub'), acts: [install('outline')] };
  return { ...source, st: 'idle', ic: 'sparkles', t: t('jobs.launcher.idle'), from, sub: t('jobs.launcher.idle.sub'), acts: [install()] };
}

// The orange prompt on the Console tab, only when the console is in Y2JB's firmware range and YouTube is installed.
export function launcherBanner() {
  const el = h('button', { class: 'launcher-tip', type: 'button', hidden: true, onclick: openLauncher },
    icon('sparkles'),
    h('span', { class: 'tx' }, h('b', { text: t('jobs.launcher.tip') }), h('span', { text: t('jobs.launcher.tip.sub') })),
    icon('chev', 'i chev'));
  const paint = () => {
    if (!el.isConnected && el.dataset.on) { subs.delete(paint); return; }
    if (el.isConnected) el.dataset.on = '1';
    const s = state.launcher;
    el.hidden = !(s && s.supported && s.youtube && !s.installed);
  };
  subs.add(paint);
  paint();
  ensure();
  return el;
}

export function openLauncher() {
  ensure();
  openSheet({ title: t('jobs.launcher.title'), body: jobCard('launcher'), dismiss: false, actions: [{ label: t('common.close'), cls: 'outline', value: false }] });
}

// The HEN update and the launcher in one place: the same cards as their own sheets, stacked.
function updateCenter() {
  return h('div', { class: 'ucenter' }, jobCard('update'),
    h('div', { class: 'usplit' }, h('p', { class: 'k', text: t('jobs.launcher.title') })),
    jobCard('launcher'));
}

function cheatsBody(s) {
  if (running(s)) {
    const f = pct(s);
    return { ic: 'download', t: t('jobs.cheats.title'), sub: t('jobs.cheats.downloading') + (f ? ' ' + fmtPct(f) : ''), prog: f, acts: [btn(t('common.cancel'), 'x', () => cancel('cheats'), 'ghost')] };
  }
  const go = btn(t('common.download'), 'download', downloadCheats, s && s.state === 'ok' ? 'outline' : 'primary');
  if (s && s.state === 'error') return { ic: 'alert', t: t('jobs.cheats.title'), sub: errText(s), acts: [go] };
  if (s && s.state === 'ok') return { ic: 'check', t: t('jobs.cheats.title'), sub: t('jobs.cheats.ok'), acts: [go] };
  return { ic: 'download', t: t('jobs.cheats.title'), sub: t('jobs.cheats.idle'), acts: [go] };
}

// A live card for `update`, `launcher` or `cheats`.
export function jobCard(kind) {
  const el = h('div', { class: 'up' });
  const paint = () => {
    if (!el.isConnected && el.dataset.on) { subs.delete(paint); return; }
    if (el.isConnected) el.dataset.on = '1';
    if (kind === 'update' || kind === 'launcher') {
      paintUpdate(el, kind === 'update' ? updateBody(state.update) : launcherBody(state.launcher));
      return;
    }
    const b = cheatsBody(state[kind]);
    clear(el,
      h('div', { class: 'top' }, h('span', { class: 'ic' }, icon(b.ic)),
        h('div', { class: 'tx' }, h('p', { class: 't ell', text: b.t }), h('p', { class: 'muted', style: { fontSize: '.875rem' }, text: b.sub }))),
      b.d ? h('p', { class: 'muted', style: { fontSize: '.875rem', overflowWrap: 'anywhere' }, text: b.d }) : null,
      b.prog != null ? h('div', { class: 'prog' + (b.prog ? '' : ' ind') }, h('i', { style: { transform: `scaleX(${b.prog})` } })) : null,
      b.acts && b.acts.length ? h('div', { class: 'acts' }, b.acts) : null);
  };
  subs.add(paint);
  paint();
  ensure();
  return el;
}

// Toolbox rows that start these jobs on the TV (they open TV pages there): the web runs them itself.
export const JOB_ROWS = { id_update_check: ['update', 'check'], id_update_download: ['update', 'download'], id_launcher_install: ['launcher', 'install'], id_download_cheats: ['cheats', 'start'] };

// Resolves once the job started (true while it still runs), so a caller's spinner can stop.
export async function runJobRow(id) {
  const [kind, what] = JOB_ROWS[id];
  await ensure();
  let started = null;
  if (!running(state[kind])) {
    if (kind === 'cheats' && !(await confirmCheats())) return false;
    if (kind === 'launcher' && !(await confirmLauncher())) return false;
    started = start(kind, what);
  }
  const body = kind === 'update' ? updateCenter() : jobCard(kind);
  const title = kind === 'cheats' ? t('jobs.cheats.sheet') : kind === 'launcher' ? t('jobs.launcher.title') : t('jobs.update.center');
  openSheet({ title, body, dismiss: false, actions: [{ label: t('common.close'), cls: 'outline', value: false }] });
  await started;
  return running(state[kind]);
}
