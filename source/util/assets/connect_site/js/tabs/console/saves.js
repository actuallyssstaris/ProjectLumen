// Save games (#/console/saves, #/console/saves/<user>/<title>): every user's PS5 and PS4 saves per game, and backups
// as zips in /data/AniketosHEN/saves: back up, download, upload, restore, delete, with live SSE `saves` progress.
// Saves are sealed for this PS5 and the user that made them; the texts say so wherever it matters.
import { h, icon, clear, row, empty, errorState, skeletonRows } from '../../ui/dom.js';
import { t, tn, fmtBytes, fmtDate, fmtPct } from '../../i18n.js';
import { pageHead, thumb, helpNote, sectionLabel } from '../../ui/kit.js';
import { get, post, del, enc } from '../../api.js';
import { on } from '../../sse.js';
import { go } from '../../router.js';
import { toast, toastErr } from '../../ui/toast.js';
import { openSheet, confirmSheet } from '../../ui/sheet.js';
import { withApproval, requestApproval } from '../../ui/approve.js';
import { bigUploadCard } from '../payloads/bigupload.js';
import { prependPlatform } from '../../ui/platform.js';

const KIND = { auto: t('saves.kind.auto'), upload: t('saves.kind.upload') };
const ERR = {
  game_running: t('saves.err.game_running'),
  no_save: t('errors.no_save'),
  busy: t('saves.err.busy'),
  other_console: t('errors.other_console'),
  other_user: t('errors.other_user'),
};
const MAX_ZIP = 8 * 1024 ** 3;

let data = null, backups = null, job = null, userSel = '', query = '', showAll = false;
let view = null; // {kind:'list'|'game', user, title, paint()} of the open page

const when = fmtDate;
const crumb = (label, to) => h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', 'aria-label': t('common.back'), onclick: to }, icon('back'), label));
const fail = (e) => { if (ERR[e.code]) e.message = ERR[e.code]; toastErr(e); };

function userName(id) {
  const us = (data && data.users) || [];
  const i = us.findIndex((u) => u.id === id);
  if (i < 0) return t('saves.user', { n: id });
  return us[i].name || t('saves.user', { n: i + 1 });
}
const multiUser = () => data && data.users.filter((u) => data.items.some((x) => x.user === u.id)).length > 1;
const itemOf = (user, title) => data && data.items.find((x) => x.user === user && x.title_id === title);
const zipUrl = (b) => '/api/v1/saves/backups/' + b.id.split('/').map(enc).join('/') + '/zip';
const bpath = (b) => '/saves/backups/' + b.id.split('/').map(enc).join('/');

async function load() {
  const [d, b, j] = await Promise.all([get('/saves'), get('/saves/backups'), get('/saves/job').catch(() => null)]);
  data = d;
  backups = b.items || [];
  if (j && (!j.finished || (job && job.job === j.job))) job = j;
  if (userSel && !data.users.some((u) => u.id === userSel)) userSel = '';
}

function refresh() {
  return load().then(() => view && view.paint()).catch(() => {});
}

// --- the job card (backup or restore) -----------------------------------------------------

function jobCard(mine = () => true) {
  const box = h('div', { class: 'section tjob', hidden: true });
  box.paint = () => {
    if (view && view.busy) view.busy(!!job && !job.finished);
    if (!job || job.state === 'idle' || !mine(job)) { box.hidden = true; return; }
    box.hidden = false;
    const restore = job.kind === 'restore', run = !job.finished, bad = job.state === 'error';
    const name = (itemOf(job.user, job.title_id) || {}).name || job.title_id;
    const f = job.total ? Math.min(1, job.done / job.total) : 0;
    const title = run ? (restore ? t('saves.job.restoring', { name }) : job.titles_total > 1 ? t('saves.job.backing_many', { n: job.titles_done + 1, total: job.titles_total }) : t('saves.job.backing', { name }))
      : bad ? (restore ? t('saves.job.restore_failed') : t('saves.job.backup_stopped')) : restore ? t('saves.job.restored') : t('saves.job.backup_done');
    const skipped = (job.skipped || []).length;
    const sub = run ? [t('common.of', { done: fmtBytes(job.done), total: fmtBytes(job.total) }), job.titles_total > 1 ? name : ''].filter(Boolean).join(' · ')
      : bad ? job.error || t('common.something_wrong')
        : restore ? t('saves.job.restored.sub', { name })
          : [t('saves.job.saved_to', { n: (job.made || []).length, folder: '/data/AniketosHEN/saves' }), skipped ? t('saves.job.skipped', { n: skipped }) : ''].filter(Boolean).join(' · ');
    const one = !run && !bad && !restore && (job.made || []).length === 1 ? { id: job.made[0] } : null;
    clear(box, h('div', { class: 'up', role: 'status' },
      h('div', { class: 'top' }, h('span', { class: 'ic' }, icon(run ? (restore ? 'restart' : 'save') : bad ? 'alert' : 'check')),
        h('div', { class: 'tx' }, h('p', { class: 't', text: title }),
          h('p', { class: 'muted' + (bad ? ' hint err' : ''), style: { fontSize: '.875rem', marginTop: '2px', overflowWrap: 'anywhere' }, text: sub })),
        run && job.total ? h('span', { class: 'mono', text: fmtPct(Math.floor(f * 100) / 100) }) : null),
      run ? h('div', { class: 'prog' + (job.total ? '' : ' ind') }, h('i', { style: job.total ? { transform: `scaleX(${f})` } : null })) : null,
      run ? null : h('div', { class: 'acts' },
        one ? h('a', { class: 'btn primary sm', href: zipUrl(one), download: '' }, icon('download'), t('saves.download_zip')) : null,
        h('button', { class: 'btn ghost sm', type: 'button', onclick: () => { job = null; box.paint(); } }, t('common.close')))));
  };
  box.paint();
  return box;
}

on('saves', (d) => {
  if (job && job.job !== d.job && !job.finished) return;
  const ended = d.finished && !(job && job.finished && job.job === d.job);
  job = d;
  if (view) view.job.paint();
  if (ended) {
    toast(d.state === 'ok' ? (d.kind === 'restore' ? t('saves.job.restored') : t('saves.job.backup_done')) : (d.error || t('common.failed')), d.state === 'ok' ? 'ok' : 'err', 4200);
    refresh();
  }
});
on('changed', (d) => { if (d.domain === 'saves' && view && !(job && !job.finished)) refresh(); });

// --- actions ------------------------------------------------------------------------------

async function backup(body, label) {
  if (job && !job.finished) return toast(ERR.busy, 'err');
  try {
    job = await post('/saves/backup', body);
    if (view) view.job.paint();
    toast(label, 'ok');
  } catch (e) { fail(e); }
}

async function restore(b, force) {
  const it = itemOf(b.user, b.title_id);
  if (!force) {
    const ok = await confirmSheet({
      title: t('saves.restore.title', { name: b.name || b.title_id }), ok: t('common.restore'), danger: true,
      text: t('saves.restore.text', { name: b.name || b.title_id, user: userName(b.user), when: when(b.created) }) + ' '
        + (it && it.running ? t('saves.restore.running') : t('saves.restore.keep_closed')),
    });
    if (!ok) return;
  }
  try {
    job = await withApproval(() => post(bpath(b) + '/restore', force ? { force: true } : {}), t('saves.reason.restore'));
    if (view) view.job.paint();
  } catch (e) {
    if (e.code === 'unverified' && !force) {
      const ok = await confirmSheet({
        title: t('saves.unverified.title'), ok: t('saves.unverified.ok'), danger: true, text: t('saves.unverified.text'),
      });
      if (ok) return restore(b, true);
      return;
    }
    fail(e);
  }
}

async function remove(b) {
  const ok = await confirmSheet({
    title: t('saves.delete.title'), ok: t('common.delete'), danger: true,
    text: t('saves.delete.text', { name: b.name || b.title_id, user: userName(b.user), when: when(b.created), size: fmtBytes(b.size) }),
  });
  if (!ok) return;
  try {
    await withApproval(() => del(bpath(b)), t('saves.reason.delete'));
    backups = backups.filter((x) => x.id !== b.id);
    if (view) view.paint();
    toast(t('saves.deleted'), 'ok');
  } catch (e) { fail(e); }
}

function backupActions(b) {
  openSheet({
    title: b.name || b.title_id,
    text: [when(b.created), KIND[b.kind], fmtBytes(b.size), userName(b.user)].filter(Boolean).join(' · '),
    dismiss: null,
    actions: [
      { label: t('saves.download_zip'), icon: 'download', cls: 'primary', onclick: (close) => { close(); h('a', { href: zipUrl(b), download: '' }).click(); } },
      { label: t('common.restore'), icon: 'restart', cls: 'outline', onclick: (close) => { close(); restore(b); } },
      { label: t('common.delete'), icon: 'trash', cls: 'outline', onclick: (close) => { close(); remove(b); } },
    ],
  });
}

// --- rows ---------------------------------------------------------------------------------

function saveRow(it) {
  const slots = it.slots.length;
  const r = row({
    lead: thumb(it.icon, 'save'), t: it.name || it.title_id,
    s: [multiUser() && !userSel ? userName(it.user) : '', t('saves.slots', { n: slots }), fmtBytes(it.size)].filter(Boolean).join(' · '),
    d: t('saves.last_saved', { when: when(it.modified) }),
    tap: () => go('console', 'saves', it.user, it.title_id),
    end: [it.running ? h('span', { class: 'pill ok' }, h('span', { class: 'dot on' }), t('common.running')) : null, icon('chev', 'i chev')],
  });
  prependPlatform(r.querySelector('.s'), it.platform);
  return r;
}

function backupRow(b, withName = true) {
  const it = itemOf(b.user, b.title_id);
  return row({
    lead: thumb('/api/v1/apps/' + enc(b.title_id) + '/icon', 'save'),
    t: withName ? b.name || b.title_id : when(b.created),
    s: [withName ? when(b.created) : '', KIND[b.kind]].filter(Boolean).join(' · '),
    d: [fmtBytes(b.size), withName && multiUser() && !userSel ? userName(b.user) : ''].filter(Boolean).join(' · '),
    cls: 'bkrow' + (it ? '' : ' gone'),
    tap: () => backupActions(b),
    end: h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('saves.backup.actions'), onclick: (e) => { e.stopPropagation(); backupActions(b); } }, icon('dots')),
  });
}

// --- list page ------------------------------------------------------------------------------

function listPage() {
  const head = pageHead({ title: t('saves.title'), sub: ' ' });
  const lead = head.querySelector('.lead');
  const chips = h('div', { class: 'chips', role: 'tablist', 'aria-label': t('console.id.user') });
  const names = h('div');
  const search = h('input', { class: 'field', type: 'search', placeholder: t('common.search_games'), 'aria-label': t('saves.search'), autocomplete: 'off', spellcheck: 'false',
    value: query, oninput: () => { query = search.value; paint(); } });
  const allBtn = h('button', { class: 'btn primary', type: 'button', onclick: () => backup(userSel ? { user: userSel } : {}, t('saves.started')) }, icon('save'), h('span', { text: t('saves.backup_all') }));
  const saves = h('div', null, skeletonRows(4, false));
  const bks = h('div');
  const jc = jobCard();

  function paint() {
    if (!data) return;
    const q = query.trim().toLowerCase();
    const match = (x) => (!userSel || x.user === userSel) && (!q || (x.name || '').toLowerCase().includes(q) || x.title_id.toLowerCase().includes(q));
    const items = data.items.filter(match).sort((a, b) => b.modified - a.modified);
    const bs = backups.filter(match);
    const size = items.reduce((n, x) => n + x.size, 0);
    lead.textContent = [t('saves.games', { n: items.length }), fmtBytes(size), t('saves.backups', { n: bs.length }), t('saves.free', { size: fmtBytes(data.free_bytes) })].join(' · ');
    allBtn.lastChild.textContent = userSel && multiUser() ? t('saves.backup_user', { user: userName(userSel) }) : t('saves.backup_all');
    allBtn.disabled = !items.length || (job && !job.finished);
    const users = data.users.filter((u) => data.items.some((x) => x.user === u.id));
    chips.hidden = users.length < 2;
    chips.replaceChildren(...[{ id: '', label: t('saves.all_users') }, ...users.map((u) => ({ id: u.id, label: userName(u.id) + (u.signed_in ? ' ·' : '') }))].map((u) =>
      h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(u.id === userSel), onclick: () => { userSel = u.id; paint(); } },
        u.label.replace(/ ·$/, ''), u.id && users.find((x) => x.id === u.id).signed_in ? h('span', { class: 'cn', text: t('saves.signed_in') }) : null)));
    clear(names, users.length > 1 && users.some((u) => !u.name)
      ? h('button', { class: 'btn ghost sm', type: 'button', style: { margin: '-.25rem 0 .5rem' }, onclick: async () => { if (await requestApproval(t('approve.reason.user_names'))) refresh(); } }, icon('eye'), t('saves.show_names'))
      : null);
    clear(saves, items.length ? h('div', { class: 'list' }, items.map(saveRow))
      : h('div', { class: 'list' }, q ? empty('search', t('common.no_matches'), t('saves.empty.query', { q: query })) : empty('save', t('saves.empty'), t('saves.empty.text'))));
    const shown = showAll ? bs : bs.slice(0, 20);
    clear(bks, bs.length ? h('div', { class: 'list' }, shown.map((b) => backupRow(b))) : h('div', { class: 'list' }, empty('save', t('saves.backups.empty'), t('saves.backups.empty.text'))),
      bs.length > shown.length ? h('button', { class: 'btn ghost sm', type: 'button', style: { marginTop: '.5rem' }, onclick: () => { showAll = true; paint(); } }, t('saves.show_all', { n: bs.length })) : null);
  }

  view = { kind: 'list', paint, job: jc, busy: (b) => { allBtn.disabled = b || !data || !data.items.length; } };
  load().then(paint).catch((e) => { lead.textContent = ''; clear(saves, h('div', { class: 'list' }, errorState(e, () => { clear(saves, skeletonRows(4, false)); load().then(paint).catch(() => {}); }))); });
  if (data) paint();
  return [crumb(t('tab.console'), () => go('console')), head, chips, names,
    h('div', { class: 'logbar' }, search, allBtn), jc,
    h('div', { class: 'section' }, sectionLabel(t('saves.on_ps5')), saves),
    h('div', { class: 'section' }, sectionLabel(t('saves.backups.title')), bks),
    helpNote(...tn('saves.help', { folder: h('b', { text: '/data/AniketosHEN/saves' }) }))];
}

// --- one game ------------------------------------------------------------------------------

function gamePage(user, title) {
  const head = pageHead({ title: (itemOf(user, title) || {}).name || title, sub: ' ' });
  const sum = h('div', { class: 'tsum' });
  const slots = h('div', null, skeletonRows(3, false));
  const bks = h('div');
  const jc = jobCard((j) => j.titles_total > 1 || (j.user === user && j.title_id === title));
  const now = h('button', { class: 'btn primary', type: 'button', onclick: () => backup({ user, title_id: title }, t('saves.started')) }, icon('save'), t('saves.backup_now'));
  const up = bigUploadCard({
    key: 'savezip', ic: 'upload', title: t('saves.upload.title'),
    tip: () => t('saves.upload.tip', { files: title + '/sdimg_…' }),
    exts: ['zip'], accept: '.zip,application/zip', path: `/saves/${enc(user)}/${enc(title)}/upload`,
    reason: t('saves.reason.upload'),
    check: async (f) => (f.size > MAX_ZIP ? t('upload.max', { size: '8 ' + t('units.GB') }) : ''),
    free: () => (data ? data.free_bytes : null), exists: () => false,
    note: (item) => item && item.check ? h('p', { class: 'hint' + (item.check === 'unverified' ? '' : ' err'), style: { marginTop: '.5rem' },
      text: item.check === 'unverified' ? t('saves.upload.unverified') : ERR[item.check] || '' }) : null,
    done: (item, file, close) => (item.id && (!item.check || item.check === 'unverified') ? h('button', { class: 'btn primary', type: 'button', onclick: () => {
      close(); restore({ id: item.id, user, title_id: title, name: head.querySelector('.h1').textContent, created: Date.now() / 1000, size: file.size }); } }, icon('restart'), t('saves.restore_it')) : null),
    after: () => refresh(),
  });

  function paint() {
    if (!data) return;
    const it = itemOf(user, title);
    const bs = backups.filter((b) => b.user === user && b.title_id === title);
    head.querySelector('.h1').textContent = (it && it.name) || (bs[0] && bs[0].name) || title;
    prependPlatform(clear(head.querySelector('.lead'), [title, userName(user)].filter(Boolean).join(' · ')), it && it.platform);
    clear(sum, thumb('/api/v1/apps/' + enc(title) + '/icon', 'save', 'lg'),
      h('div', { class: 'tx' },
        h('p', { class: 'big mono', text: it ? fmtBytes(it.size) : '–' }),
        h('p', { class: 'muted', text: it ? t('saves.slots', { n: it.slots.length }) + ' · ' + t('saves.last_saved', { when: when(it.modified) }) : t('saves.none_user') }),
        it && it.running ? h('p', { style: { marginTop: '.5rem' } }, h('span', { class: 'pill ok' }, h('span', { class: 'dot on' }), t('saves.running_restore'))) : null));
    now.disabled = !it || it.running || (job && !job.finished);
    clear(slots, it && it.slots.length ? h('div', { class: 'list' }, it.slots.map((s) => row({
      ic: 'save', t: s.subtitle || s.name, s: [s.subtitle ? s.name : '', fmtBytes(s.size)].filter(Boolean).join(' · '), d: [s.detail, when(s.modified)].filter(Boolean).join(' · '),
    }))) : h('div', { class: 'list' }, empty('save', t('saves.slots.empty'), t('saves.slots.empty.text'))));
    clear(bks, bs.length ? h('div', { class: 'list' }, bs.map((b) => backupRow(b, false)))
      : h('div', { class: 'list' }, empty('save', t('saves.game.backups.empty'), t('saves.game.backups.empty.text'))));
  }

  view = { kind: 'game', user, title, paint, job: jc, busy: (b) => { const it = itemOf(user, title); now.disabled = b || !it || it.running; } };
  load().then(paint).catch((e) => clear(slots, h('div', { class: 'list' }, errorState(e, () => load().then(paint).catch(() => {})))));
  if (data) paint();
  return [crumb(t('saves.title'), () => go('console', 'saves')), head, sum,
    h('div', { class: 'tacts' }, now, h('p', { class: 'muted', text: t('saves.saves_to', { folder: '/data/AniketosHEN/saves' }) })), jc,
    h('div', { class: 'section' }, sectionLabel(t('saves.slots.title')), slots),
    h('div', { class: 'section' }, sectionLabel(t('saves.backups.title')), bks),
    h('div', { class: 'section' }, sectionLabel(t('saves.upload')), up)];
}

// Console page part: #/console/saves[/user/title].
export function savesView(arg) {
  const [user, title] = (arg || '').split('/');
  return h('div', { class: 'saves' }, user && title ? gamePage(user, title) : listPage());
}

export const savesRow = () => row({ ic: 'save', t: t('saves.title'), s: t('saves.row.sub'), tap: () => go('console', 'saves'), end: icon('chev', 'i chev') });
