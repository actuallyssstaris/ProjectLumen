// Cheats (#/console/cheats, #/console/cheats/<title id>): the installed games that have cheat files, the running game's
// cheats with live switches (the same cheat engine as the TV's in-game menu), other games read only, and the
// cheat collection download. Live updates: SSE `changed` {cheats} (a switch moved here or on the TV), `app`, `cheats`.
import { h, icon, clear, row, empty, errorState, skeletonRows, switchEl, setSwitch } from '../../ui/dom.js';
import { pageHead, thumb, sectionLabel, helpNote } from '../../ui/kit.js';
import { get, post, enc } from '../../api.js';
import { on } from '../../sse.js';
import { go } from '../../router.js';
import { toast, toastErr } from '../../ui/toast.js';
import { withApproval } from '../../ui/approve.js';
import { jobCard } from '../../ui/jobs.js';
import { prependPlatform } from '../../ui/platform.js';
import { t, tn, fmtNum } from '../../i18n.js';

let games = null, query = '', view = null; // view: the last page drawn {id, el, reload}
const busy = new Set(); // cheat keys with a switch in flight

const crumb = (label, to) => h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', 'aria-label': t('common.back'), onclick: to }, icon('back'), label));
const section = (label, ...kids) => h('div', { class: 'section' }, label ? sectionLabel(label) : null, kids);


function reasonText(d) {
  switch (d.reason) {
    case 'not_running': return d.installed ? t('cheats.reason.not_running') : t('cheats.reason.not_installed');
    case 'other_version': return d.installed_version ? t('cheats.reason.other_version', { version: d.version, installed: d.installed_version }) : t('cheats.reason.other_version.unknown', { version: d.version });
    case 'no_match': return t('cheats.reason.no_match');
    case 'no_process': return t('cheats.reason.no_process');
    default: return t('cheats.reason.offline');
  }
}

// --- one game's cheats -------------------------------------------------------------------

// Groups of cheat rows. Same cheats as last time: only the switches move (no flicker on SSE refetches).
function paintGroups(box, d) {
  const sig = d.session + '\n' + d.groups.map((g) => g.cheats.map((c) => c.key).join('\n')).join('\n');
  if (box.dataset.sig === sig) {
    for (const g of d.groups) for (const c of g.cheats) {
      const sw = box.querySelector(`[data-key="${CSS.escape(c.key)}"]`);
      if (sw && !busy.has(c.key)) setSwitch(sw, c.enabled);
    }
    return;
  }
  box.dataset.sig = sig;
  clear(box, d.groups.map((g) => [
    sectionLabel([g.authors.join(', '), g.format].filter(Boolean).join(' · ') || t('cheats.title')),
    h('div', { class: 'list' }, g.cheats.map((c) => {
      const sw = switchEl(c.enabled, (next, b) => flip(d, c, b, next), c.name);
      sw.dataset.key = c.key;
      sw.disabled = !d.live;
      const r = row({ t: c.name || t('cheats.one'), s: c.description || null, end: sw, cls: 'cht' + (d.live ? '' : ' ro'), tap: d.live ? () => sw.click() : null });
      r.dataset.q = (c.name + ' ' + c.description).toLowerCase();
      return r;
    }))]));
  filterCheats(box);
}

function filterCheats(box) {
  const q = query.trim().toLowerCase();
  for (const r of box.querySelectorAll('.cht')) r.hidden = !!q && !r.dataset.q.includes(q);
}

async function flip(d, c, sw, next) {
  if (!d.live || busy.has(c.key)) return;
  busy.add(c.key);
  setSwitch(sw, next);
  sw.disabled = true;
  try {
    await post(`/cheats/${enc(d.title_id)}/toggle`, { session: d.session, key: c.key, enabled: next });
    c.enabled = next;
  } catch (e) {
    setSwitch(sw, c.enabled);
    toastErr(e);
    if (shown()) view.reload(); // a new game session or other files: fetch the list again
  } finally {
    busy.delete(c.key);
    sw.disabled = !d.live;
  }
}

// The state line over a game's cheats: Live, or why the switches are off (and a Start button when that helps).
function statusBox(d) {
  if (d.live) return h('div', { class: 'cstat' }, h('span', { class: 'pill ok' }, h('span', { class: 'dot on' }), t('cheats.live')), h('p', { class: 'muted', text: t('cheats.live.note') }));
  const start = d.reason === 'not_running' && d.installed
    ? h('button', { class: 'btn outline sm', type: 'button', onclick: (e) => launch(d, e.currentTarget) }, icon('play'), t('cheats.start')) : null;
  return h('div', { class: 'cstat' }, h('span', { class: 'pill' }, icon(d.reason === 'other_version' ? 'alert' : 'lock'), d.reason === 'other_version' ? t('cheats.other_version') : t('cheats.read_only')),
    h('p', { class: 'muted', text: reasonText(d) }), start);
}

async function launch(d, b) {
  b.disabled = true;
  try {
    await withApproval(() => post(`/apps/${enc(d.title_id)}/launch`), t('approve.reason.start_game'));
    toast(t('cheats.starting', { name: d.name }), 'ok');
    setTimeout(() => { if (shown()) view.reload(); }, 4000); // the game's process takes a moment to come up
  } catch (e) {
    if (e.code === 'other_running') e.message = t('errors.other_running');
    toastErr(e);
  } finally { b.disabled = false; }
}

// --- list page ----------------------------------------------------------------------------

function gameRow(g) {
  const tags = [g.version && t('common.version', { version: g.version }), t('cheats.files', { n: g.files })].filter(Boolean).join(' · ');
  const r = row({ lead: thumb(g.icon, 'pad', 'lg'), t: g.name, s: tags, d: g.match ? null : t('cheats.only_for', { versions: g.versions.join(', ') }),
    cls: g.match ? '' : 'oldv', tap: () => go('console', 'cheats', g.title_id), end: icon('chev', 'i chev') });
  prependPlatform(r.querySelector('.s'), g.platform);
  r.dataset.q = (g.name + ' ' + g.title_id).toLowerCase();
  return r;
}

function listPage() {
  const head = pageHead({ title: t('cheats.title'), sub: ' ' });
  const lead = head.querySelector('.lead');
  const now = h('div', { class: 'cwrap' }), others = h('div', { class: 'cwrap' }, skeletonRows(4, false)), cheatsBox = h('div', { class: 'cbox' });
  let nowData = null;
  const paintList = () => {
    const q = query.trim().toLowerCase();
    const rest = games.items.filter((g) => !g.running && (!q || g.title_id.toLowerCase().includes(q) || g.name.toLowerCase().includes(q)));
    const none = (ic, t, text) => section(null, h('div', { class: 'list' }, empty(ic, t, text)));
    if (rest.length) clear(others, section(games.items.some((g) => g.running) ? t('cheats.other_games') : t('cheats.with_cheats'), h('div', { class: 'list' }, rest.map(gameRow))));
    else if (q) clear(others, none('search', t('common.no_matches'), t('cheats.empty.query', { q: query })));
    else if (!games.items.length) clear(others, none('wand', t('cheats.empty'), games.collection.titles
      ? t('cheats.empty.none') : t('cheats.empty.download')));
    else clear(others);
    filterCheats(cheatsBox);
  };
  const paintNow = () => {
    const runId = games.running;
    const g = runId && games.items.find((x) => x.title_id === runId);
    if (!g) nowData = null; // the card goes: build it again when a game with cheats runs
    if (!runId) { clear(now, section(t('console.now_playing'), helpNote(t('cheats.now.none')))); return; }
    if (!g) { clear(now, section(t('console.now_playing'), helpNote(t('cheats.now.no_cheats')))); return; }
    if (!nowData || nowData.title_id !== runId) clear(now, section(t('console.now_playing'), skeletonRows(4)));
  };
  const load = async (refresh) => {
    try {
      games = await get('/cheats');
      const c = games.collection;
      lead.textContent = t('cheats.count', { n: games.items.length }) + (c.titles ? ' · ' + t('cheats.collection.count', { n: c.titles, count: fmtNum(c.titles) }) : '');
      paintNow();
      paintList();
      const runId = games.running;
      if (runId && games.items.some((x) => x.title_id === runId)) {
        const d = await get(`/cheats/${enc(runId)}`);
        if (!nowData || nowData.title_id !== d.title_id) {
          clear(now, section(t('console.now_playing'), h('div', { class: 'tsum' }, thumb(d.icon, 'pad', 'lg'),
            h('div', { class: 'tx' }, h('p', { class: 't', text: d.name }), h('p', { class: 'muted', text: [d.title_id, d.installed_version && t('common.version', { version: d.installed_version })].filter(Boolean).join(' · ') })),
            h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('cheats.open', { name: d.name }), onclick: () => go('console', 'cheats', d.title_id) }, icon('chev'))),
          h('div', { class: 'cst' }), cheatsBox));
          delete cheatsBox.dataset.sig;
        }
        nowData = d;
        clear(now.querySelector('.cst'), statusBox(d));
        paintGroups(cheatsBox, d);
      } else nowData = null;
      if (refresh) toast(t('common.list_refreshed'), 'ok');
    } catch (e) {
      lead.textContent = '';
      if (!games) clear(others, h('div', { class: 'list' }, errorState(e, () => load())));
      else toastErr(e);
    }
  };
  const search = h('input', { class: 'field', type: 'search', placeholder: t('cheats.search'), 'aria-label': t('cheats.search'), autocomplete: 'off', spellcheck: 'false',
    value: query, oninput: () => { query = search.value; if (games) paintList(); } });
  view = { id: '', el: now, reload: () => load() };
  load();
  return [crumb(t('tab.console'), () => go('console')), head,
    h('div', { class: 'logbar' }, search, h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('common.refresh'), title: t('common.refresh'), onclick: () => load(true) }, icon('refresh'))),
    now, others,
    section(t('jobs.cheats.title'), jobCard('cheats'), helpNote(...tn('cheats.help', { folder: h('b', { text: '/data/AniketosHEN/cheats' }) })))];
}

// --- game page ----------------------------------------------------------------------------

function gamePage(id) {
  const known = games && games.items.find((g) => g.title_id === id);
  const head = pageHead({ title: (known && known.name) || id, sub: id });
  prependPlatform(head.querySelector('.lead'), known && known.platform);
  const sum = h('div', { class: 'tsum' }, thumb(known && known.icon, 'pad', 'lg'), h('div', { class: 'tx' }));
  const stat = h('div'), chips = h('div', { class: 'chips', role: 'tablist', 'aria-label': t('cheats.version_chips') }), box = h('div', { class: 'cbox' }, skeletonRows(6));
  let version = '';
  const load = async () => {
    try {
      const d = await get(`/cheats/${enc(id)}` + (version ? '?version=' + enc(version) : ''));
      if (!box.isConnected && box.dataset.sig) return;
      head.querySelector('.h1').textContent = d.name;
      prependPlatform(clear(head.querySelector('.lead'), d.title_id), d.platform || (known && known.platform));
      if (sum.firstChild.classList.contains('none') && d.icon) sum.firstChild.replaceWith(thumb(d.icon, 'pad', 'lg'));
      clear(sum.querySelector('.tx'), h('p', { class: 'big mono', text: String(d.count) }),
        h('p', { class: 'muted', text: t('cheats.for_version', { n: d.count, version: d.version }) + (d.installed_version ? ' · ' + t('cheats.installed_version', { version: d.installed_version }) : '') }));
      clear(stat, statusBox(d));
      chips.hidden = d.versions.length < 2;
      chips.replaceChildren(...d.versions.map((v) => h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(v === d.version),
        onclick: () => { version = v; load(); } }, v, v === d.installed_version ? h('span', { class: 'cn', text: t('cheats.installed_chip') }) : null)));
      paintGroups(box, d);
    } catch (e) { if (!box.dataset.sig) clear(box, h('div', { class: 'list' }, errorState(e, load))); else toastErr(e); }
  };
  view = { id, el: box, reload: load };
  load();
  return [crumb(t('cheats.title'), () => go('console', 'cheats')), head, sum, stat, h('div', { class: 'section' }, chips, box)];
}

// SSE: a switch moved (here or on the TV), a game started or closed, the collection finished downloading.
const shown = () => view && view.el.isConnected;
on('changed', (d) => { if (d.domain === 'cheats' && shown()) view.reload(); });
on('app', () => setTimeout(() => { if (shown()) view.reload(); }, 1500)); // a game's process needs a moment
on('cheats', (s) => { if (s.state === 'ok' && shown() && !view.id) view.reload(); });

// Console page part: #/console/cheats[/title id].
export function cheatsView(id) {
  return h('div', { class: 'cheats' }, id ? gamePage(id) : listPage());
}

export const cheatsRow = () => row({ ic: 'wand', t: t('cheats.title'), s: t('cheats.row.sub'), tap: () => go('console', 'cheats'), end: icon('chev', 'i chev') });
