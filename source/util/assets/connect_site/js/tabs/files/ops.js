// File operations: calls to /files/*, the "never overwrite" conflict flow (the text editor's save is the one exception), background jobs (SSE `files`, polled as a
// fallback) and uploads, all shown in one transfers tray.
import { h, icon, clear } from '../../ui/dom.js';
import { t, has, lang, fmtPct } from '../../i18n.js';
import { get, post, del, enc, upload as xhrUpload } from '../../api.js';
import { on } from '../../sse.js';
import { toast, toastErr } from '../../ui/toast.js';
import { openSheet, confirmSheet } from '../../ui/sheet.js';
import { withApproval, requestApproval } from '../../ui/approve.js';
import { fi, kindIcon, fmtBytes } from './kinds.js';

export const base = (p) => p.slice(p.lastIndexOf('/') + 1) || '/';
export const parent = (p) => p.slice(0, p.lastIndexOf('/')) || '/';
export const join = (dir, name) => (dir === '/' ? '' : dir) + '/' + name;
export const fileUrl = (p, inline) => '/api/v1/files/download?path=' + enc(p) + (inline ? '&inline=1' : '');

// Names the server accepts: 1..255 bytes, no "/", no NUL, not "." or "..".
export function nameError(v) {
  if (!v.trim()) return t('files.name.empty');
  if (v === '.' || v === '..' || /[/\0]/.test(v)) return t('files.name.bad');
  if (new TextEncoder().encode(v).length > 255) return t('files.name.long');
  return '';
}

// Other languages: this tab's own text for a code (files.err.<code>) before the site-wide one. English keeps the
// server's message, which names the exact thing.
function fail(e) {
  if (e && lang() !== 'en-US' && has('files.err.' + e.code)) e.message = t('files.err.' + e.code);
  toastErr(e);
}

// The console takes 1000 paths and a 64 KiB body per request.
function tooMany(paths) {
  if (paths.length <= 1000 && JSON.stringify(paths).length < 60000) return false;
  toast(t('files.err.too_many'), 'err', 4200);
  return true;
}

let tray = null, changedFn = () => {};
const items = new Map(); // key -> {el, kind, job?, xhr?, state}

export function mountTray(el, onChanged) { tray = el; changedFn = onChanged; paintTray(); }

function paintTray() {
  if (!tray) return;
  tray.hidden = !items.size;
  const head = tray.querySelector('.th') || h('div', { class: 'th' });
  const running = [...items.values()].filter((x) => x.state === 'running').length;
  clear(head, h('span', { class: 't', text: running ? t('files.tray.running', { n: running }) : t('files.tray.done') }),
    running ? null : h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('common.close'), onclick: () => { items.clear(); paintTray(); } }, icon('x')));
  tray.replaceChildren(head, ...[...items.values()].map((x) => x.el));
  tray.closest('.fm')?.classList.toggle('busy', !!items.size);
}

// A name cut in the middle, so "Astro_Bot_v1.04.pkg" keeps its ".pkg": the head shrinks with an ellipsis, the tail stays.
function midName(name) {
  const dot = name.lastIndexOf('.');
  const keep = dot > 0 && name.length - dot <= 8 ? name.length - dot + 3 : 6;
  if (name.length <= keep + 4) return h('span', { class: 't', text: name, title: name });
  return h('span', { class: 't mid', title: name }, h('span', { class: 'a', text: name.slice(0, -keep) }), h('span', { class: 'b', text: name.slice(-keep) }));
}

function trayItem(key, ic, name, sub, onCancel) {
  const bar = h('i'), s = h('span', { class: 's', text: sub }), stop = onCancel ? h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('common.cancel'), title: t('common.cancel'), onclick: onCancel }, icon('x')) : null;
  const el = h('div', { class: 'ti' }, h('span', { class: 'tic' }, ic),
    h('span', { class: 'tx' }, midName(name), s, h('span', { class: 'prog' }, bar)), stop);
  const x = { el, state: 'running',
    set(f, text) { bar.style.transform = `scaleX(${Math.max(0, Math.min(1, f))})`; if (text != null) s.textContent = text; },
    end(ok, text) {
      x.state = ok ? 'ok' : 'err';
      el.classList.add(ok ? 'ok' : 'err');
      if (stop) stop.remove();
      el.querySelector('.tic').replaceChildren(icon(ok ? 'check' : 'alert'));
      s.textContent = text;
      if (ok) bar.style.transform = 'scaleX(1)';
      setTimeout(() => { if (items.get(key) === x) { items.delete(key); paintTray(); } }, ok ? 4000 : 9000);
      paintTray();
    } };
  items.set(key, x);
  paintTray();
  return x;
}

// --- jobs: copy / move / delete / zip / unzip -----------------------------------------------------------------------------------

const jobs = new Map(); // job id -> {x, op, poll}
const OPS = { copy: ['files.job.copy', 'copyto'], move: ['files.job.move', 'movefolder'], delete: ['files.job.delete', 'trash'],
  zip: ['files.job.zip', 'archive'], unzip: ['files.job.unzip', 'unarchive'] };

function onJob(s) {
  const j = s && jobs.get(s.job);
  if (!j) return;
  const f = s.total ? s.done / s.total : 0;
  if (s.state === 'running') {
    const amt = s.unit === 'items' ? t('common.of', { done: s.done, total: s.total }) : s.total ? t('common.of', { done: fmtBytes(s.done), total: fmtBytes(s.total) }) : fmtPct(f);
    j.x.set(f, [s.name !== j.label ? s.name : '', amt].filter(Boolean).join(' · '));
    return;
  }
  clearInterval(j.poll);
  jobs.delete(s.job);
  const ok = s.state === 'ok';
  j.x.end(ok, ok ? t('files.job.' + j.op + '.done', { n: j.n }) + (s.skipped ? ' · ' + t('files.job.skipped', { n: s.skipped }) : '') : s.state === 'cancelled' || s.error === 'cancelled' ? t('files.job.cancelled') : t(has('files.err.' + s.error) ? 'files.err.' + s.error : 'files.err.io'));
  if (!ok && s.state !== 'cancelled') toast(t('files.job.failed', { what: t(OPS[j.op][0], { n: j.n }) }), 'err', 4200);
  changedFn();
}
on('files', onJob);

function track(op, jobId, n, label) {
  const x = trayItem('job' + jobId, fi(OPS[op][1]), label, t(OPS[op][0], { n }),
    async () => { try { onJob(await del('/files/jobs/' + jobId)); } catch (e) { fail(e); } });
  // SSE moves the bar; a slow poll covers a dropped stream and a missed last event.
  const poll = setInterval(async () => { try { onJob(await get('/files/jobs/' + jobId)); } catch (e) {
    if (e.code === 'not_found') onJob({ job: jobId, state: 'error', error: 'io' }); // the HEN restarted: the job is gone
  } }, 1500);
  jobs.set(jobId, { x, op, n, poll, label });
}

// Every change to files (and reading system files) needs a PIN or a yes on the PS5: the console answers 403
// approval_required otherwise, and withApproval asks the TV and tries again.
const SAVE = () => t('approve.reason.save_files');
export const asked = (fn, reason) => withApproval(fn, reason || t('approve.reason.default'));
// Uploads ask first: a refusal after the whole file went up would waste the transfer.
async function ensureApproved() {
  const s = await get('/session').catch(() => null);
  if (!s || s.approved || s.trust_all || (s.pin && s.authed)) return;
  if (!(await requestApproval(SAVE()))) { const x = new Error(t('errors.not_approved')); x.code = 'not_approved'; throw x; }
}

// The text editor's save, the one write over an existing file. @was: the size and mtime GET /files/text gave; the
// console answers 409 "changed" when the file is not that one any more. Answers the new {size, mtime} or null.
export async function saveText(path, text, was) {
  try {
    await ensureApproved();
    const d = await xhrUpload('/files/text?path=' + enc(path) + '&size=' + was.size + '&mtime=' + was.mtime, new File([text], base(path)), null, () => {});
    changedFn();
    return d;
  } catch (e) { fail(e); return null; }
}

// 409 exists -> "Keep both" (the server picks "name (2)") or stop. Never a replace: the server has none.
async function keepBoth(e, what) {
  if (e.code !== 'exists') throw e;
  const ok = await confirmSheet({ title: t('files.exists.title'), text: (e.message ? e.message + ' ' : '') + t('files.exists.text', { what }), ok: t('files.keep_both') });
  return ok;
}

// A job of @n items shown as @label; a taken name offers "Keep both".
async function start(op, body, n, label) {
  const send = (on_conflict) => withApproval(() => post('/files/' + op, { ...body, ...(on_conflict ? { on_conflict } : {}) }), SAVE());
  try {
    let d;
    try { d = await send(); } catch (e) { if (!(await keepBoth(e, label))) return false; d = await send('rename'); }
    track(op, d.job, n, label);
    return true;
  } catch (e) { fail(e); return false; }
}

export function transfer(op, paths, dest) {
  if (tooMany(paths)) return false;
  return start(op, { paths, dest }, paths.length, paths.length === 1 ? base(paths[0]) : t('files.n_items', { n: paths.length }));
}

// Create zip: @paths into @dest/@name. Unpack: zip @path into a new folder in @dest named after it.
export function zip(paths, dest, name) { return !tooMany(paths) && start('zip', { paths, dest, name }, paths.length, name); }
export function unzip(path, dest) { return start('unzip', { path, dest }, 1, base(path).replace(/\.[^.]+$/, '')); }

// @kept: selected read-only items left out of the delete (named in the sheet, so nothing is dropped silently).
export async function remove(paths, entries, kept = 0) {
  if (tooMany(paths)) return false;
  const names = entries.map((e) => e.name);
  const list = h('div', { class: 'list fm-dl' }, entries.slice(0, 8).map((e) => h('div', { class: 'row' }, h('span', { class: 'ic' }, kindIcon(e)),
    h('span', { class: 'tx' }, h('span', { class: 't', text: e.name }), e.type === 'dir' ? h('span', { class: 's', text: t('files.delete.folder') }) : h('span', { class: 's', text: fmtBytes(e.size) })))),
    entries.length > 8 ? h('div', { class: 'row info' }, h('span', { class: 'tx' }, h('span', { class: 't', text: t('files.delete.more', { n: entries.length - 8 }) }))) : null);
  const ok = await confirmSheet({ title: names.length === 1 ? t('files.delete.title1', { name: names[0] }) : t('files.delete.title', { n: names.length }),
    text: t('files.delete.text') + (kept ? ' ' + t('files.delete.skipped', { n: kept }) : ''), ok: t('common.delete'), danger: true, body: list });
  if (!ok) return false;
  try {
    const d = await withApproval(() => post('/files/delete', { paths }), t('files.reason.delete'));
    track('delete', d.job, paths.length, names.length === 1 ? names[0] : t('files.n_items', { n: names.length }));
    return true;
  } catch (e) { fail(e); return false; }
}

// mkdir / rename answer at once; a conflict offers "Keep both".
export async function simple(path, body, what) {
  try { return await withApproval(() => post(path, body), SAVE()); } catch (e) {
    try { if (!(await keepBoth(e, what))) return null; return await withApproval(() => post(path, { ...body, on_conflict: 'rename' }), SAVE()); } catch (e2) { fail(e2); return null; }
  }
}

// --- uploads: one after another, each with its own bar; "Keep both" asked once per batch ----------------------------

let upSeq = 0, queue = Promise.resolve();
export function uploadFiles(files, dir) {
  const list = [...files].filter((f) => f && f.name);
  if (!list.length) return;
  let policy = ''; // '' ask, 'rename' keep both, 'skip'
  for (const f of list) {
    const key = 'up' + ++upSeq;
    let aborted = false;
    const x = trayItem(key, fi('upload'), f.name, t('files.up.waiting', { size: fmtBytes(f.size) }), () => {
      aborted = true;
      if (x.xhr) x.xhr.abort(); else x.end(false, t('files.job.cancelled'));
    });
    queue = queue.then(async () => {
      if (aborted) return;
      try { await ensureApproved(); } catch (e) { x.end(false, e.message); return; }
      const send = (c) => {
        const p = xhrUpload('/files/upload?dir=' + enc(dir) + '&name=' + enc(f.name) + (c ? '&on_conflict=' + c : ''), f, null,
          (fr) => x.set(fr, t('common.of', { done: fmtBytes(f.size * fr), total: fmtBytes(f.size) })));
        x.xhr = xhrUpload.current;
        return p;
      };
      // Asked once per batch; true = keep both.
      const ask = async () => {
        if (!policy) policy = (await openSheet({ title: t('files.exists.title'), dismiss: 'skip',
          text: t('files.up.exists', { name: f.name }) + (list.length > 1 ? ' ' + t('files.up.exists_all', { n: list.length }) : ''),
          actions: [{ label: t('files.keep_both'), cls: 'primary', value: 'rename' }, { label: t('files.skip'), cls: 'outline', value: 'skip' }] })) || 'skip';
        if (policy === 'skip') x.end(false, t('files.up.skipped'));
        return policy === 'rename';
      };
      try {
        // The name is checked before sending: the console answers 409 and hangs up while a big file is still going
        // up, which the browser reports as a network error.
        let c = policy === 'rename' ? 'rename' : '';
        if (!c && await get('/files/stat?hidden=1&path=' + enc(join(dir, f.name))).then(() => true, () => false)) {
          if (!(await ask())) return;
          c = 'rename';
        }
        if (aborted) return;
        x.set(0, t('files.up.sending'));
        let d;
        try { d = await send(c); } catch (e) {
          if (e.code !== 'exists' || c) throw e;
          if (!(await ask())) return;
          d = await send('rename');
        }
        x.end(true, t('files.up.done', { name: base(d.path) }));
        changedFn();
      } catch (e) {
        if (e.code !== 'aborted') fail(e); // first: it puts this tab's wording into e.message
        x.end(false, e.code === 'aborted' ? t('files.job.cancelled') : e.message);
      }
    });
  }
}

export function download(paths) {
  paths.forEach((p, i) => setTimeout(() => {
    const a = h('a', { href: fileUrl(p), download: base(p) });
    document.body.append(a);
    a.click();
    a.remove();
  }, i * 400)); // browsers drop clicks that come too close together
}
