// Trophies (#/console/trophies, #/console/trophies/<NPWR id>): the signed-in user's trophy sets with progress per grade,
// a set's trophies (hidden ones blurred until tapped), and unlock or lock selected / all with live SSE `trophies` progress.
import { h, icon, clear, row, empty, errorState, skeletonRows } from '../../ui/dom.js';
import { pageHead, thumb } from '../../ui/kit.js';
import { get, post, enc } from '../../api.js';
import { on } from '../../sse.js';
import { go } from '../../router.js';
import { toast, toastErr } from '../../ui/toast.js';
import { confirmSheet } from '../../ui/sheet.js';
import { withApproval } from '../../ui/approve.js';
import { gradeIcon } from '../../ui/ps5icons.js';
import { platformGlyph } from '../../ui/platform.js';
import { t, fmtDate, fmtPct } from '../../i18n.js';

const GRADES = ['platinum', 'gold', 'silver', 'bronze'];
const gradeName = (g) => t('trophies.grade.' + (GRADES.includes(g) ? g : 'unknown'));
const FILTERS = [['all', t('common.all')], ['locked', t('trophies.locked')], ['unlocked', t('trophies.unlocked')]];

let sets = null, query = '', filter = 'all';
const details = new Map(); // set id -> GET /trophies/{id}
const revealed = new Set(); // "set:trophy" hidden trophies the player tapped open
let cur = null, selected = new Set(), job = null, results = new Map();

const when = fmtDate;
const pctOf = (s) => fmtPct(s.total && s.total.all ? Math.round((100 * s.earned.all) / s.total.all) / 100 : 0);
const crumb = (label, to) => h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', 'aria-label': t('common.back'), onclick: to }, icon('back'), label));

function failView(e, retry) {
  if (e.code === 'no_user') return h('div', { class: 'list' }, empty('user', t('trophies.no_user'), t('trophies.no_user.text'), retryBtn(retry)));
  if (e.code === 'unsupported') return h('div', { class: 'list' }, empty('alert', t('trophies.unsupported'), t('trophies.unsupported.text')));
  return h('div', { class: 'list' }, errorState(e, retry));
}
const retryBtn = (fn) => h('button', { class: 'btn outline', type: 'button', onclick: fn }, icon('refresh'), t('common.try_again'));

// Earned/total per grade, each with the console's own trophy cup; `named` adds the grade's name under it.
const grades = (s, named) => h('span', { class: 'grades' + (named ? ' named' : '') }, GRADES.filter((g) => s.total[g]).map((g) =>
  h('span', { class: 'gr ' + g, title: gradeName(g) }, gradeIcon(g), h('span', { class: 'mono', text: `${s.earned[g] || 0}/${s.total[g]}` }),
    named ? h('span', { class: 'gn', text: gradeName(g) }) : null)));
const fill = (s) => `scaleX(${s.total.all ? s.earned.all / s.total.all : 0})`;
const meter = (s) => h('div', { class: 'meter' }, h('i', { style: { transform: fill(s) } }));
// The summary's bar: a segment per grade in its colour, as wide as that grade's earned share of all trophies; the rest is track.
// A grade with nothing earned (or none in the set) keeps a zero-width segment, so a later paint slides it open.
const segs = (bar, s) => GRADES.forEach((g, i) => {
  const n = s.earned[g] || 0, seg = bar.children[i];
  seg.classList.toggle('z', !n);
  seg.style.flexBasis = (s.total.all ? (100 * n) / s.total.all : 0) + '%';
});
const plat = (s) => (s.platform ? platformGlyph(s.platform) : null);

// The installed game's pictures (title_id from its npbind.dat; null when the game is not installed).
const appPic = (s, what) => (s.title_id ? `/api/v1/apps/${enc(s.title_id)}/${what}` : null);
function fadeImg(cls, src, lazy) {
  const img = h('img', { class: cls, src, alt: '', decoding: 'async', loading: lazy ? 'lazy' : null });
  if (img.complete && img.naturalWidth) img.classList.add('on'); // cached: no fade on a redraw
  else img.addEventListener('load', () => img.classList.add('on'), { once: true });
  img.addEventListener('error', () => img.remove(), { once: true });
  return img;
}
// Behind a card or the header: the game's background picture over its icon blurred and scaled up (all a set without one shows).
const art = (s, lazy) => h('div', { class: 'tart', 'aria-hidden': 'true' },
  fadeImg('blur', appPic(s, 'icon') || s.icon, lazy), s.title_id ? fadeImg('pic', appPic(s, 'background'), lazy) : null);

// The set's icon, or the installed game's when the console cannot read the set's.
function setThumb(s) {
  const box = thumb(s.icon, 'trophy', 'lg'), img = box.querySelector('img'), alt = appPic(s, 'icon');
  if (img && alt) img.addEventListener('error', () => box.replaceWith(thumb(alt, 'trophy', 'lg')), { once: true });
  return box;
}

// --- sets ------------------------------------------------------------------------------

// One game: its art darkened behind the set's icon, name, platform, progress and grades.
function setCard(s) {
  const open = () => go('console', 'trophies', s.id);
  const el = h('div', { class: 'tcard', role: 'button', tabindex: '0', 'aria-label': s.name || s.id }, art(s, true),
    h('div', { class: 'top' }, setThumb(s),
      h('div', { class: 'tx' }, h('p', { class: 'nm', text: s.name || s.id }),
        h('p', { class: 'sub' }, plat(s), h('span', { text: t('common.of', { done: s.earned.all, total: s.total.all }) + ' · ' + pctOf(s) })))),
    meter(s), grades(s));
  el.addEventListener('click', open);
  el.addEventListener('keydown', (e) => { if ((e.key === 'Enter' || e.key === ' ') && e.target === el) { e.preventDefault(); open(); } });
  return el;
}

function paintSets(list, lead) {
  const q = query.trim().toLowerCase();
  const shown = sets.filter((s) => !q || (s.name || '').toLowerCase().includes(q) || s.id.toLowerCase().includes(q));
  const earned = sets.reduce((n, s) => n + s.earned.all, 0), total = sets.reduce((n, s) => n + s.total.all, 0);
  lead.textContent = t('saves.games', { n: sets.length }) + ' · ' + t('trophies.of', { n: total, done: earned });
  clear(list, shown.length ? h('div', { class: 'tcards' }, shown.map(setCard))
    : h('div', { class: 'list' }, q ? empty('search', t('common.no_matches'), t('saves.empty.query', { q: query })) : empty('trophy', t('trophies.empty'), t('trophies.empty.text'))));
}

function setsPage() {
  const head = pageHead({ title: t('trophies.title'), sub: ' ' });
  const lead = head.querySelector('.lead');
  const list = h('div', null, skeletonRows(5, false));
  const search = h('input', { class: 'field', type: 'search', placeholder: t('common.search_games'), 'aria-label': t('trophies.search'), autocomplete: 'off', spellcheck: 'false',
    value: query, oninput: () => { query = search.value; if (sets) paintSets(list, lead); } });
  const load = async (refresh) => {
    try {
      sets = (await get('/trophies')).items || [];
      paintSets(list, lead);
      if (refresh) toast(t('common.list_refreshed'), 'ok');
    } catch (e) { lead.textContent = ''; clear(list, failView(e, () => load())); }
  };
  if (sets) paintSets(list, lead);
  load();
  return [crumb(t('tab.console'), () => go('console')), head,
    h('div', { class: 'logbar' }, search, h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('common.refresh'), title: t('common.refresh'), onclick: () => load(true) }, icon('refresh'))),
    list];
}

// --- one set ------------------------------------------------------------------------------

function trophyRow(d, tr) {
  const key = d.id + ':' + tr.id;
  const blur = tr.hidden && !tr.unlocked && !revealed.has(key);
  const res = results.get(tr.id);
  const sel = selected.has(tr.id);
  const status = tr.unlocked ? t('trophies.unlocked_at', { when: when(tr.unlocked_at) }) : res && !res.ok ? t('common.failed_with', { error: res.error || t('common.error') }) : tr.hidden ? t('trophies.hidden_locked') : t('trophies.locked');
  const tick = h('button', { class: 'tick', type: 'button', role: 'checkbox', 'aria-checked': String(sel), 'aria-label': t('trophies.select', { name: blur ? t('trophies.hidden') : tr.name }),
    onclick: (e) => { e.stopPropagation(); toggle(tr.id); } }, icon(sel ? 'checkbox' : 'uncheck'));
  const r = row({
    lead: thumb(tr.icon, 'trophy'), t: tr.name || t('trophies.n', { n: tr.id }), s: tr.description || '',
    cls: 'trow' + (blur ? ' blur' : '') + (tr.unlocked ? ' got' : '') + (sel ? ' sel' : '') + (res && !res.ok ? ' bad' : ''),
    tap: () => {
      if (r.classList.contains('blur')) { revealed.add(key); r.classList.remove('blur'); r.querySelector('.reveal').remove(); return; }
      toggle(tr.id);
    },
    end: tick,
  });
  r.querySelector('.tx').append(h('span', { class: 'meta' }, h('span', { class: 'gr ' + tr.grade }, gradeIcon(tr.grade), gradeName(tr.grade)), h('span', { text: status })));
  if (blur) r.querySelector('.tx').append(h('span', { class: 'reveal' }, icon('eye'), t('trophies.reveal')));
  rows.set(tr.id, r);
  return r;
}
const rows = new Map(); // trophy id -> its row, so a pick updates in place (no image reload)

function toggle(id) {
  if (job && !job.finished) return;
  const on = !selected.has(id);
  if (on) selected.add(id); else selected.delete(id);
  const r = rows.get(id), tick = r && r.querySelector('.tick');
  if (tick) { r.classList.toggle('sel', on); tick.setAttribute('aria-checked', String(on)); tick.replaceChildren(icon(on ? 'checkbox' : 'uncheck')); }
  paintBar();
}

function paintBar() {
  const d = details.get(cur);
  if (!parts || !d) return;
  const busy = job && !job.finished;
  const picked = d.trophies.filter((t) => selected.has(t.id)), got = picked.filter((t) => t.unlocked).length;
  parts.all.disabled = !d.trophies.some((t) => !t.unlocked) || busy;
  parts.lockAll.disabled = !d.trophies.some((t) => t.unlocked) || busy;
  parts.bar.hidden = !selected.size;
  // a pick of only unlocked trophies can only be locked, and the other way round; a mixed pick offers both, counted
  const mixed = got && got < picked.length;
  parts.count.textContent = mixed ? '' : t('trophies.selected', { n: selected.size });
  for (const b of parts.bar.querySelectorAll('button')) b.disabled = busy;
  parts.unlock.hidden = got === picked.length;
  parts.lock.hidden = !got;
  parts.unlock.lastChild.textContent = mixed ? t('trophies.unlock_n', { n: picked.length - got }) : t('trophies.unlock');
  parts.lock.textContent = mixed ? t('trophies.lock_n', { n: got }) : t('trophies.lock');
}

let parts = null; // the open set page's live parts

function paintTrophies() {
  if (!parts || !parts.list.isConnected) return;
  const d = details.get(cur);
  if (!d) return;
  const n = (f) => d.trophies.filter((t) => (f === 'locked' ? !t.unlocked : f === 'unlocked' ? t.unlocked : true)).length;
  parts.chips.replaceChildren(...FILTERS.map(([id, label]) => h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(id === filter),
    onclick: () => { filter = id; paintTrophies(); } }, label, h('span', { class: 'cn mono', text: String(n(id)) }))));
  const shown = d.trophies.filter((t) => (filter === 'locked' ? !t.unlocked : filter === 'unlocked' ? t.unlocked : true));
  rows.clear();
  clear(parts.list, shown.length ? h('div', { class: 'list' }, shown.map((t) => trophyRow(d, t)))
    : h('div', { class: 'list' }, empty('trophy', filter === 'locked' ? t('trophies.all_unlocked') : t('trophies.none_unlocked'), filter === 'locked' ? t('trophies.all_unlocked.text') : t('trophies.none_unlocked.text'))));
  paintBar();
}

// The header: the game's art across the page fading into it, its icon on top, then name and platform.
// Drawn again only when what it shows changed, so the pictures do not reload.
function paintHero(d) {
  const key = [d.name, d.title_id, d.platform].join('|');
  if (parts.hero.dataset.key === key) return;
  parts.hero.dataset.key = key;
  const src = appPic(d, 'icon') || d.icon || `/api/v1/trophies/${enc(d.id)}/icon`;
  const logo = h('img', { class: 'logo', src, alt: '', decoding: 'async' });
  logo.addEventListener('error', () => logo.replaceWith(thumb(null, 'trophy', 'logo')), { once: true });
  clear(parts.hero, art(d, false), parts.crumb, logo,
    h('h1', { class: 'nm', text: d.name || d.id }),
    h('p', { class: 'type' }, plat(d), d.name ? h('span', { class: 'mono', text: d.id }) : null));
}

function paintSummary(d) {
  const sub = t('trophies.of', { n: d.total.all, done: d.earned.all }) + (d.updated ? ' · ' + t('trophies.last', { when: when(d.updated) }) : '');
  if (parts.sum.firstChild) { // in place, so the bar slides
    parts.sum.querySelector('.big').textContent = pctOf(d);
    parts.sum.querySelector('.muted').textContent = sub;
    segs(parts.sum.querySelector('.gbar'), d);
    parts.sum.querySelector('.grades').replaceWith(grades(d, true));
    return;
  }
  const bar = h('div', { class: 'gbar', 'aria-hidden': 'true' }, GRADES.map((g) => h('i', { class: g }))); // the counts under it say the same
  segs(bar, d);
  clear(parts.sum, h('div', { class: 'line' }, h('p', { class: 'big mono', text: pctOf(d) }), h('p', { class: 'muted', text: sub })),
    bar, grades(d, true));
}

function paintJob() {
  if (!parts || !parts.job.isConnected) return;
  if (!job) { parts.job.hidden = true; return; }
  parts.job.hidden = false;
  const f = job.total ? job.done / job.total : 0;
  const rs = job.results || [];
  const ok = rs.filter((r) => r.ok && !r.already).length, already = rs.filter((r) => r.already).length, bad = rs.filter((r) => !r.ok).length;
  const lk = !!job.lock, w = lk ? 'lock' : 'unlock';
  const text = !job.finished ? t('trophies.job.progress', { done: job.done, total: job.total }) + (job.last && !job.last.ok ? ' · ' + t('trophies.job.last_failed', { error: job.last.error || t('common.error') }) : '')
    : job.all ? (rs[0] && !rs[0].ok ? t('common.failed_with', { error: rs[0].error || t('common.error') }) : t(`trophies.job.${w}.all`))
      : [ok && t(`trophies.job.${w}.n`, { n: ok }), already && t(`trophies.job.${w}.already`, { n: already }), bad && t('trophies.job.failed', { n: bad })].filter(Boolean).join(' · ') || t('common.done');
  clear(parts.job, h('div', { class: 'up' },
    h('div', { class: 'top' }, h('span', { class: 'ic' }, icon(!job.finished ? 'trophy' : bad ? 'alert' : 'check')),
      h('div', { class: 'tx' }, h('p', { class: 't', text: job.finished ? t(`trophies.job.${w}.done`) : t(`trophies.job.${w}.running${job.all ? '.all' : ''}`) }),
        h('p', { class: 'muted' + (job.finished && bad ? ' hint err' : ''), style: { fontSize: '.875rem', marginTop: '2px' }, text }))),
    !job.finished ? h('div', { class: 'prog' + (job.total ? '' : ' ind') }, h('i', { style: job.total ? { transform: `scaleX(${f})` } : null })) : null,
    job.finished ? h('div', { class: 'acts' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: () => { job = null; results.clear(); paintJob(); paintTrophies(); } }, t('common.close'))) : null));
}

async function refreshSet(id) {
  const d = await get(`/trophies/${enc(id)}`);
  details.set(id, d);
  if (sets) sets = sets.map((s) => (s.id === id ? { ...s, earned: d.earned, total: d.total, updated: d.updated } : s));
  if (parts && cur === id && parts.list.isConnected) { paintSummary(d); paintTrophies(); }
  return d;
}

function finish(r) {
  if (!job || job.finished) return; // SSE and the POST answer both bring the end
  job = { lock: job.lock, ...r, finished: true };
  results = new Map((r.results || []).filter((x) => x.id != null).map((x) => [x.id, x]));
  for (const [id, x] of results) if (x.ok) selected.delete(id);
  paintJob();
  refreshSet(r.id).catch(() => {});
  const bad = (r.results || []).filter((x) => !x.ok).length;
  const w = job.lock ? 'lock' : 'unlock';
  toast(bad ? t(`trophies.toast.${w}.failed`, { n: bad }) : t(`trophies.toast.${w}`), bad ? 'err' : 'ok', 4200);
}

// Unlock (lock = false) or lock the picked trophies that are not that way yet, or all of the set.
async function change(lock, all) {
  const d = details.get(cur);
  if (!d || (job && !job.finished)) return;
  const todo = d.trophies.filter((t) => t.unlocked === lock && (all || selected.has(t.id)));
  const ids = all ? null : todo.map((t) => t.id);
  const n = todo.length;
  if (!n) return;
  const plat = todo.some((t) => t.grade === 'platinum'), platLeft = d.trophies.some((t) => t.grade === 'platinum' && t.unlocked);
  const w = lock ? 'lock' : 'unlock';
  const text = t(`trophies.confirm.${w}.text`, { n })
    + (lock ? (plat && !all ? ' ' + t('trophies.confirm.lock.plat_first') : !plat && platLeft ? ' ' + t('trophies.confirm.lock.plat_stays') : '')
      : plat && !all ? ' ' + t('trophies.confirm.unlock.plat_last') : '');
  const ok = await confirmSheet({ title: all ? t(`trophies.confirm.${w}.all`, { name: d.name }) : t(`trophies.confirm.${w}.n`, { n }), ok: all ? t(`trophies.${w}_all`) : t(`trophies.${w}`), danger: true, text });
  if (!ok) return;
  job = { id: cur, name: d.name, all, lock, finished: false, done: 0, total: n, results: [] };
  results.clear();
  paintJob();
  paintTrophies();
  try {
    const r = await withApproval(() => post(`/trophies/${enc(cur)}/${lock ? 'lock' : 'unlock'}`, all ? { all: true } : { ids }),
      t(`trophies.reason.${w}`));
    if (r && r.finished) finish(r); else if (r) { job = { ...job, ...r }; paintJob(); } // 202: still running, SSE brings the end
  } catch (e) {
    job = null;
    paintJob();
    paintTrophies();
    if (e.code === 'busy') e.message = t('trophies.err.busy');
    toastErr(e);
  }
}

on('trophies', (d) => {
  if (!job || job.finished || (d.job != null && job.job != null && d.job !== job.job) || d.id !== job.id) return;
  if (d.finished) return finish(d);
  job = { ...job, job: d.job, done: d.done, total: d.total, last: d.last, results: d.last ? [...job.results.filter((x) => x.id !== d.last.id), d.last] : job.results };
  if (d.last && d.last.id != null) {
    results.set(d.last.id, d.last);
    const set = details.get(d.id), tr = set && set.trophies.find((x) => x.id === d.last.id), r = rows.get(d.last.id);
    if (tr && d.last.ok && tr.unlocked === !!job.lock) {
      tr.unlocked = !job.lock;
      tr.unlocked_at = job.lock ? null : Math.floor(Date.now() / 1000);
      selected.delete(tr.id);
      const g = tr.grade in set.earned ? tr.grade : 'bronze', k = job.lock ? -1 : 1;
      set.earned = { ...set.earned, [g]: set.earned[g] + k, all: set.earned.all + k };
      if (parts && cur === d.id && parts.sum.isConnected) paintSummary(set);
    }
    if (tr && r && r.isConnected) r.replaceWith(trophyRow(set, tr)); // this row only: the others keep their loaded pictures
  }
  paintJob();
  paintBar();
});

function setPage(id) {
  if (cur !== id) { selected = new Set(); filter = 'all'; if (!job || job.finished) { job = null; results.clear(); } }
  cur = id;
  const known = details.get(id) || (sets || []).find((s) => s.id === id);
  const all = h('button', { class: 'btn outline', type: 'button', onclick: () => change(false, true) }, icon('checks'), t('trophies.unlock_all'));
  const lockAll = h('button', { class: 'btn outline', type: 'button', onclick: () => change(true, true) }, icon('lock'), t('trophies.lock_all'));
  const lockSel = h('button', { class: 'btn outline sm', type: 'button', onclick: () => change(true, false) }, t('trophies.lock'));
  const unlockSel = h('button', { class: 'btn primary sm', type: 'button', onclick: () => change(false, false) }, icon('trophy'), h('span', { text: t('trophies.unlock') }));
  const count = h('span', { class: 'n' });
  const bar = h('div', { class: 'selbar', hidden: true }, count,
    h('button', { class: 'btn ghost sm', type: 'button', onclick: () => { for (const id of [...selected]) toggle(id); } }, t('trophies.clear')),
    lockSel, unlockSel);
  parts = { hero: h('div', { class: 'thero' }), crumb: crumb(t('trophies.title'), () => go('console', 'trophies')), sum: h('div', { class: 'tsum' }), chips: h('div', { class: 'chips', role: 'tablist', 'aria-label': t('apps.filter') }), list: h('div', null, skeletonRows(6, false)),
    all, lockAll, lock: lockSel, unlock: unlockSel, bar, count, job: h('div', { class: 'section tjob', hidden: true }) };
  paintHero(known ? { ...known, id } : { id });
  if (known && known.total) paintSummary(known);
  const load = () => refreshSet(id).then((d) => {
    if (cur !== id) return;
    paintHero({ ...d, id });
    paintSummary(d);
    paintTrophies();
  }).catch((e) => { if (cur === id) clear(parts.list, failView(e, load)); });
  if (details.has(id)) paintTrophies();
  load();
  paintJob();
  return [parts.hero, parts.sum,
    h('div', { class: 'tacts' }, all, lockAll, h('p', { class: 'muted', text: t('trophies.tap') })),
    parts.job, h('div', { class: 'section' }, parts.chips, parts.list), bar];
}

// Console page part: #/console/trophies[/id].
export function trophiesView(id) {
  return h('div', { class: 'troph' }, id ? setPage(id) : setsPage());
}

export const trophiesRow = () => row({ ic: 'trophy', t: t('trophies.title'), s: t('trophies.row.sub'), tap: () => go('console', 'trophies'), end: icon('chev', 'i chev') });
