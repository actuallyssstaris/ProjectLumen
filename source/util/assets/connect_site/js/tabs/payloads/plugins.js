// Plugins = only ELF/PRX/SPRX things: ELF plugins (crit daemon), game plugins (SPRX manager list) and the
// per-game plugin folders. Upload: AniketosHEN .elf -> POST /plugins, a game's .prx/.sprx/.elf -> POST /sprx
// (X-Title-Id = a title id from GET /apps or "all");
// both answer the item, the lists follow via SSE changed{plugins|sprx} (docs/remote-api.md, S2).
import { h, icon, clear, row, switchEl, setSwitch, skeletonRows, errorState, empty, debounce } from '../../ui/dom.js';
import { t, fmtBytes, fmtPct } from '../../i18n.js';
import { sectionLabel, helpNote, thumb } from '../../ui/kit.js';
import { get, post, patch, del, enc, upload } from '../../api.js';
import { toast, toastErr } from '../../ui/toast.js';
import { openSheet, actionSheet, confirmSheet } from '../../ui/sheet.js';
import { withApproval, requestApproval } from '../../ui/approve.js';
import { checkElf } from './upload.js';
import { chooseType } from './bigupload.js';
import { on } from '../../sse.js';
import { prependPlatform } from '../../ui/platform.js';

let host = null, plugins = null, sprx = null, folders = null, card = null, input = null;

const base = (p) => String(p || '').split('/').pop();

function status(p) { return [p.version && 'v' + p.version, p.running ? t('common.running') : t('plugins.stopped'), p.autostart ? t('payloads.seg.autostart') : null].filter(Boolean).join(' · '); }

// Every plugin/SPRX action answers the fresh list.
const fresh = (list, kind) => { if (Array.isArray(list)) { if (kind === 'sprx') sprx = list; else plugins = list; } paint(); };
const titleText = (id) => (!id || id === 'all' ? t('plugins.all_games') : id);

async function fileMenu(f) {
  const v = await actionSheet({ title: f.name, text: titleText(f.title) + ' · ' + fmtBytes(f.size), items: [{ label: t('pkg.delete_file'), icon: 'trash', value: 'delete', danger: true }] });
  if (v !== 'delete') return;
  if (!(await confirmSheet({ title: t('payloads.delete.title', { name: f.name }), text: t('plugins.delete.file.text'), ok: t('common.delete'), danger: true }))) return;
  try { folders = (await withApproval(() => del(`/sprx/folders/${enc(f.title)}/${enc(f.name)}`))).items; paint(); toast(t('plugins.deleted'), 'ok'); } catch (e) { toastErr(e); }
}

async function runSwitch(p, next, sw) {
  setSwitch(sw, next);
  try {
    fresh(await withApproval(() => post(`/plugins/${enc(p.id)}/${next ? 'start' : 'stop'}`)));
    toast(t(next ? 'payloads.started' : 'payloads.stopped', { name: p.name }), 'ok');
  } catch (e) { setSwitch(sw, !next); toastErr(e); }
}

async function pluginMenu(p) {
  const v = await actionSheet({ title: p.name, text: status(p), items: [
    { label: p.autostart ? t('plugins.no_auto') : t('payloads.auto'), icon: 'sparkles', value: 'auto' },
    p.running ? { label: t('logs.reload'), icon: 'refresh', value: 'reload' } : null,
    { label: t('plugins.delete'), icon: 'trash', value: 'delete', danger: true },
  ] });
  try {
    if (v === 'auto') {
      p.autostart = !p.autostart;
      paint();
      try { fresh(await withApproval(() => patch(`/plugins/${enc(p.id)}`, { autostart: p.autostart }))); } catch (e) { p.autostart = !p.autostart; paint(); throw e; }
    } else if (v === 'reload') {
      fresh(await withApproval(() => post(`/plugins/${enc(p.id)}/reload`)));
      toast(t('plugins.reloaded', { name: p.name }), 'ok');
    } else if (v === 'delete') {
      if (!(await confirmSheet({ title: t('payloads.delete.title', { name: p.name }), text: t('plugins.delete.text'), ok: t('common.delete'), danger: true }))) return;
      fresh(await withApproval(() => del(`/plugins/${enc(p.id)}`)));
      toast(t('payloads.deleted', { name: p.name }), 'ok');
    }
  } catch (e) { toastErr(e); }
}

async function sprxToggle(s, next, sw) {
  setSwitch(sw, next);
  try { fresh(await withApproval(() => patch(`/sprx/${enc(s.id)}`, { enabled: next })), 'sprx'); }
  catch (e) { setSwitch(sw, !next); toastErr(e); }
}

async function sprxMenu(s) {
  const v = await actionSheet({ title: base(s.path), text: s.path, items: [
    s.source ? { label: t('plugins.listed_in', { file: s.source }), icon: 'info', value: null, disabled: true }
      : { label: t('plugins.delete.file'), icon: 'trash', value: 'delete', danger: true },
  ] });
  if (v !== 'delete') return;
  if (!(await confirmSheet({ title: t('payloads.delete.title', { name: base(s.path) }), text: t('plugins.delete.file.text'), ok: t('common.delete'), danger: true }))) return;
  try { fresh(await withApproval(() => del(`/sprx/${enc(s.id)}`)), 'sprx'); toast(t('plugins.deleted'), 'ok'); } catch (e) { toastErr(e); }
}

// --- upload card ---------------------------------------------------------------
// "Add a plugin": the game sheet first (title from GET /apps, or all games, or an AniketosHEN ELF plugin), then
// the file. The server makes the title's folder; we only send the title id as X-Title-Id, never a path.

const HEN = '#hen'; // pseudo target: an AniketosHEN ELF plugin (POST /plugins), not tied to a game
const MB16 = 16 * 1024 * 1024;
let apps = null, target = null; // GET /apps items (once per page load); chosen target for the file input

const targetText = (id) => { const a = (apps || []).find((x) => x.title_id === id); return id === HEN ? t('plugins.hen') : a ? a.title : titleText(id); };

// A tap on a row calls choose(title) synchronously, inside the tap, so choose may open the file dialog (user gesture).
function gameSheet(file, choose) {
  const hen = !file || /\.elf$/i.test(file.name);
  const list = h('div', { class: 'list' }), games = h('div', null);
  let close, q = '';
  const done = (id) => { close(); choose(id); };
  const search = h('input', { class: 'field', type: 'search', placeholder: t('plugins.search'), 'aria-label': t('common.search_games'), autocomplete: 'off', spellcheck: 'false',
    oninput: () => { q = search.value.trim().toLowerCase(); filterGames(); } });
  // Rows are built once and only hidden by the search, so the icons do not reload while typing.
  let rows = [], box = null;
  const label = sectionLabel(''), none = h('div', { class: 'list', hidden: true }, empty('search', t('common.no_matches'), t('plugins.search.none')));
  const filterGames = () => {
    let n = 0;
    for (const [a, el] of rows) n += !(el.hidden = !!q && ![a.title, a.title_id].some((v) => v && v.toLowerCase().includes(q)));
    label.textContent = t('plugins.games_apps') + ' · ' + n;
    none.hidden = n > 0;
    if (box) box.hidden = !n;
  };
  const paintGames = () => {
    if (!apps) return;
    rows = apps.map((a) => [a, row({ lead: thumb(a.icon, 'pad'), t: a.title || a.title_id, tap: () => done(a.title_id),
      s: [a.title_id, a.version].filter(Boolean).join(' · '), end: icon('chev', 'i chev') })]);
    for (const [a, r] of rows) prependPlatform(r.querySelector('.s'), a.platform);
    box = h('div', { class: 'list' }, rows.map((r) => r[1]));
    clear(games, label, box, none);
    filterGames();
  };
  clear(list,
    row({ ic: 'grid', t: t('plugins.all_games'), s: t('plugins.all_games.sub'), tap: () => done('all'), end: icon('chev', 'i chev') }),
    hen ? row({ ic: 'plug', t: t('plugins.hen'), s: t('plugins.hen.sub'), tap: () => done(HEN), end: icon('chev', 'i chev') }) : null);
  const loadApps = () => {
    clear(games, sectionLabel(t('plugins.games_apps')), skeletonRows(4, false));
    get('/apps').then((d) => { apps = d.items || []; paintGames(); }).catch((e) => clear(games, errorState(e, loadApps)));
  };
  if (apps) paintGames(); else loadApps();
  const body = h('div', { style: { minHeight: 'min(64vh, 560px)' } }, h('div', { class: 'logbar' }, search), list, games, // no height jump while searching
    helpNote(file ? t('plugins.goes_into', { name: file.name }) : t('plugins.then_choose')));
  openSheet({ title: file ? t('plugins.which_game') : t('plugins.add'), text: file ? null : t('plugins.pick_game'), body, dismiss: null, onOpen: (c) => { close = c; } });
}

function openPicker() {
  gameSheet(null, (id) => {
    target = id;
    input.accept = id === HEN ? '.elf' : '.elf,.prx,.sprx';
    input.click();
  });
}

function idle() {
  const drop = h('div', { class: 'drop', role: 'button', tabindex: '0', onclick: openPicker, onkeydown: (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); openPicker(); } } },
    h('span', { class: 'ic' }, icon('plug')),
    h('span', { class: 'tx' }, h('span', { class: 't', text: t('plugins.add') }),
      h('p', { text: t('plugins.add.tip', { prx: '16\u00a0' + t('units.MB'), elf: '64\u00a0' + t('units.MB') }) })),
    h('span', { class: 'btn primary' }, icon('pad'), t('plugins.choose_game')));
  for (const ev of ['dragenter', 'dragover']) drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.add('over'); });
  for (const ev of ['dragleave', 'drop']) drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.remove('over'); });
  drop.addEventListener('drop', (e) => {
    const f = e.dataTransfer.files[0];
    if (f && /\.(s?prx|elf)$/i.test(f.name)) gameSheet(f, (id) => pick(f, id));
    else if (f) toast(chooseType(['prx', 'sprx', 'elf']), 'err', 4200);
  });
  card.removeAttribute('data-busy');
  clear(card, drop, input);
}

async function pick(file, id) {
  const hen = id === HEN;
  const bad = await checkElf(file, hen ? ['elf'] : ['elf', 'prx', 'sprx']);
  if (bad || (!hen && /\.s?prx$/i.test(file.name) && file.size > MB16)) { toast(bad || t('plugins.prx_max', { max: '16\u00a0' + t('units.MB') }), 'err', 4200); return; }
  send(file, !hen, hen ? '' : id);
}

async function send(file, game, title, replace) {
  card.setAttribute('data-busy', '');
  const bar = h('i'), pct = h('span', { class: 'mono', text: fmtPct(0) });
  clear(card, h('div', { class: 'up' },
    h('div', { class: 'top' }, h('span', { class: 'ic' }, icon('upload')),
      h('div', { class: 'tx' }, h('p', { class: 't ell', text: file.name }), h('p', { class: 'muted', style: { fontSize: '.875rem' }, text: targetText(game ? title : HEN) + ' · ' + fmtBytes(file.size) })), pct),
    h('div', { class: 'prog' }, bar),
    h('div', { class: 'acts' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: () => upload.current && upload.current.abort() }, icon('x'), t('common.cancel')))), input);
  try {
    const head = { ...(game ? { 'X-Title-Id': title } : {}), ...(replace ? { 'X-Replace': '1' } : {}) };
    const item = await upload(game ? '/sprx' : '/plugins', file, head, (f) => { bar.style.transform = `scaleX(${f})`; pct.textContent = fmtPct(f); });
    toast(t(item && item.replaced ? 'plugins.replaced' : 'plugins.added', { name: file.name }), 'ok');
    idle();
    setTimeout(load, game ? 0 : 1200); // the daemon's folder watcher needs a moment for ELF plugins
  } catch (e) {
    idle();
    if (e.code === 'approval_required') {
      if (await requestApproval(t('plugins.reason.add'))) return send(file, game, title, replace);
    } else if (e.code === 'exists' && !replace) {
      if (await confirmSheet({ title: t('plugins.replace.title'), text: game ? t('plugins.replace.for', { name: file.name, game: targetText(title) }) : t('upload.replace.text', { name: file.name }), ok: t('common.replace'), danger: true })) return send(file, game, title, true);
    } else if (e.code !== 'aborted') toastErr(e);
  }
}

function uploadCard() {
  if (!card) {
    input = h('input', { id: 'plugin-file', type: 'file', accept: '.elf,.prx,.sprx', class: 'sr', onchange: () => { const f = input.files[0]; input.value = ''; if (f && target) pick(f, target); } });
    card = h('div', { class: 'upcard' });
    idle();
  }
  return card;
}

function paint() {
  if (!host || !host.isConnected) return;
  const pl = plugins || [], sp = sprx || [], fo = folders || [];
  clear(host,
    uploadCard(),
    sectionLabel(t('plugins.elf') + ' · ' + pl.length),
    pl.length ? h('div', { class: 'list' }, pl.map((p) => row({ ic: 'plug', t: p.name || p.id, s: status(p), tap: () => pluginMenu(p),
      end: switchEl(p.running, (next, sw) => runSwitch(p, next, sw), t('payloads.run.aria', { name: p.name })) })))
      : h('div', { class: 'list' }, empty('plug', t('plugins.elf.empty'), t('plugins.elf.empty.text', { folder: '/data/AniketosHEN/plugins' }))),
    sectionLabel(t('plugins.game') + ' · ' + sp.length),
    sp.length ? h('div', { class: 'list' }, sp.map((s) => row({ ic: 'pad', t: base(s.path), tap: () => sprxMenu(s),
      s: (s.titles && s.titles.length ? s.titles.join(', ') : t('plugins.all_games')) + (s.loaded ? ' · ' + t('plugins.loaded') : '') + (s.source ? ' · ' + s.source : ''),
      d: s.error ? t('plugins.load_failed', { error: s.error }) : '',
      end: switchEl(s.enabled, (next, sw) => sprxToggle(s, next, sw), t('plugins.enable', { name: base(s.path) })) })))
      : h('div', { class: 'list' }, empty('pad', t('plugins.game.empty'), t('plugins.game.empty.text'))),
    sectionLabel(t('plugins.folders') + ' · ' + fo.length),
    fo.length ? h('div', { class: 'list' }, fo.map((f) => row({ ic: 'file', t: f.name, s: [targetText(f.title) + (f.title !== 'all' && targetText(f.title) !== f.title ? ' · ' + f.title : ''), f.kind && f.kind.toUpperCase(), f.size != null && fmtBytes(f.size).replace(' ', '\u00a0')].filter(Boolean).join(' · '),
      tap: () => fileMenu(f), end: icon('chev', 'i chev') })))
      : h('div', { class: 'list' }, empty('file', t('plugins.folders.empty'), t('plugins.folders.empty.text'))),
    helpNote(t('plugins.help')));
}

async function load() {
  if (!plugins) clear(host, uploadCard(), skeletonRows(4));
  try {
    let fd;
    [plugins, sprx, fd] = await Promise.all([get('/plugins'), get('/sprx'), get('/sprx/folders')]);
    folders = fd.items || [];
    paint();
    if (!apps && folders.some((f) => f.title !== 'all')) get('/apps').then((d) => { apps = apps || d.items || []; paint(); }, () => {}); // game names for the folder rows
  } catch (e) { if (!plugins) clear(host, errorState(e, load)); else toastErr(e); }
}

const refetch = debounce(() => { if (host && host.isConnected) load(); }, 400);
on('changed', (d) => { if (d.domain === 'plugins' || d.domain === 'sprx') refetch(); });

export function pluginsView(el) {
  host = el;
  if (plugins) paint();
  load();
}
