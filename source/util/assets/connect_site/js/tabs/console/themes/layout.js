/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// The layout manager (themes contract r2 7.4): personal, shared by every theme. Tabs ★ (the console's tabs only: Games and
// Media, our custom tabs, and the theme's icon for each; a theme adds no tab, round 3), Games order ★ (titles pinned first,
// the rest as the Home orders them),
// and Folders (Zhi's showFolders/drawFolders/foldGameEl/foldMove/foldDrop: games dragged into folders, reordered, taken
// out; name, space, place, colour, opacity, icon = first game, an upload or a mosaic made here). Every list drags with
// Pointer Events, and also works by tapping an item then its new place, or with the arrow buttons. Saved by the editor's
// Save bar (PUT /themes/layout with If-Match, /themes/layout/tabs).
import { h, icon, clear, switchEl, setSwitch, errorState, skeletonRows } from '../../../ui/dom.js';
import { helpNote, segmented } from '../../../ui/kit.js';
import { openSheet, confirmSheet, promptSheet, chooseSheet } from '../../../ui/sheet.js';
import { colourSheet } from '../../../ui/colour.js';
import { toast, toastErr } from '../../../ui/toast.js';
import { t } from '../../../i18n.js';
import { glyph } from '../../../ui/ps5icons.js';
import { pickGlyph } from '../../../ui/glyphpicker.js';
import { mark, appIconUrl, folderIconUrl, sendFile, safeName } from './common.js';
import { ed, valueOf, watch, editLayout, editTabs, loadLayout, loadTabs, loadGames, loadCovers, notify, field, setValues } from './state.js';
import { fieldList, fieldRow } from './fields.js';
import { consoleTabs } from './consolelook.js';
import { moveTitle, moveItem, newFolderName, folderNameError, isMosaic, mosaicName, MAX_FOLDERS, TITLE_RE } from './layoutdata.js';
import { ensureMosaic } from './mosaic.js';
import { dragSource, dropTarget, grip, onPick, unpick, pickedNow } from './dnd.js';

const SECTIONS = ['tabs', 'order', 'folders'];
const S = { section: 'folders', space: 'game', q: '' };

// Before a save: every folder whose icon is a mosaic gets the mosaic of its games now (made and uploaded here).
ed.beforeSave.push(async () => {
  if (!ed.layout) return;
  const L = ed.layout.work, cdef = valueOf('foldersColor'), adef = valueOf('foldersAlpha');
  const have = new Set(((ed.covers && ed.covers.folders) || []).map((x) => x.name));
  for (const f of L.folders) {
    if (!isMosaic(f.icon) || !f.titles.length) continue;
    try { f.icon = await ensureMosaic(f, cdef, adef, have); } catch (e) { toastErr(e); }
  }
});

const games = () => (ed.games || []).filter((g) => TITLE_RE.test(g.id));
const gameOf = (id) => games().find((g) => g.id === id) || { id, name: id, space: 'game' };
const arrowBtn = (dir, label, fn, off) => h('button', { class: 'btn ghost icon sm' + (dir === 'down' || dir === 'right' ? ' zt-flip' : ''), type: 'button', 'aria-label': label, title: label,
  disabled: off || null, onclick: (e) => { e.stopPropagation(); fn(); } }, icon(dir === 'up' || dir === 'down' ? 'arrowdown' : 'back', dir === 'up' ? 'i r180' : 'i'));

// A game as a small card: icon and name; drags (payload {game}) and taps to pick.
function gameCard(id, extra, opts = {}) {
  const g = gameOf(id);
  const img = h('img', { src: appIconUrl(id), alt: '', loading: 'lazy', draggable: false });
  img.addEventListener('error', () => img.replaceWith(h('span', { class: 'zt-noimg', text: id.slice(0, 4) })), { once: true });
  const el = h('div', { class: 'zt-gcard' + (opts.cls ? ' ' + opts.cls : ''), title: g.name + ' (' + id + ')', role: 'button', tabindex: '0' },
    grip(t('themes.layout.drag')), img, h('span', { class: 'zt-gname ell', text: g.name || id }), extra || null);
  dragSource(el, { game: id }, g.name);
  return el;
}

// The game list every section drags from: search, Games/Media, the games not filtered out.
function gamePool(filter, opts = {}) {
  const box = h('div', { class: 'zt-pool' });
  const search = h('input', { class: 'field', type: 'search', placeholder: t('common.search_games'), 'aria-label': t('common.search_games'), autocomplete: 'off', spellcheck: 'false' });
  search.value = S.q;
  const grid = h('div', { class: 'zt-ggrid' });
  const paint = () => {
    const q = S.q.trim().toLowerCase();
    const list = games().filter((g) => (opts.anySpace || (g.space || 'game') === S.space) && filter(g.id) && (!q || (g.name + ' ' + g.id).toLowerCase().includes(q)));
    clear(grid, list.length ? list.map((g) => gameCard(g.id)) : h('p', { class: 'muted zt-empty', text: q ? t('common.no_matches') : t('themes.layout.none_left') }));
  };
  search.addEventListener('input', () => { S.q = search.value; paint(); });
  const seg = opts.anySpace ? null : segmented({ items: [{ id: 'game', label: t('themes.pv.games') }, { id: 'media', label: t('themes.pv.media') }], value: S.space,
    onChange: (id) => { S.space = id; notify('select'); } });
  paint();
  if (opts.drop) dropTarget(grid, opts.drop, (p) => !!p.game);
  return clear(box, h('div', { class: 'zt-pooltop' }, seg, search), grid);
}

// ★ The theme keeps a custom tab's icon by the tab's place (aniketos_tabsCustomNIcon, as Home reads it): a tab deleted or
// added clears that place's icon, so the icon goes with the tab and a new tab never shows the old one's.
function freeSlotIcon(slot) {
  const key = 'aniketos_tabsCustom' + (Number(slot) + 1) + 'Icon', f = field(key);
  if (f && f.supported && valueOf(key)) setValues({ [key]: '' }, { undo: false });
}

// --- tabs ★ -------------------------------------------------------------------------------------------------------------

function tabsSection() {
  if (!ed.tabs) return skeletonRows(3, true);
  if (ed.tabs.error) return h('div', { class: 'list' }, errorState(ed.tabs.error, () => loadTabs(true).then(() => notify())));
  const w = ed.tabs.work, tabs = w.tabs || [];
  // Sony's tabs are always on the bar (the console answers visible: true): shown, not switched
  const stock = h('div', { class: 'list' }, (w.stock || []).map((s) => h('div', { class: 'row' }, h('span', { class: 'ic' }, icon(s.id === 'media' ? 'film' : 'pad')),
    h('span', { class: 'tx' }, h('span', { class: 't', text: s.name || t('themes.pv.' + (s.id === 'media' ? 'media' : 'games')) }), h('span', { class: 's', text: t('themes.layout.tabs.always') })))));
  const card = (tb, i) => {
    const glyphEl = tb.icon ? glyph(tb.icon) : icon('files');
    const titles = tb.titles || [];
    const inner = h('div', { class: 'zt-fgames' }, titles.length ? titles.map((id, at) => {
      const c = gameCard(id, h('span', { class: 'zt-gacts' },
        arrowBtn('left', t('themes.layout.left'), () => editTabs((x) => moveItem(x.tabs[i].titles, at, at - 1)), at === 0),
        arrowBtn('right', t('themes.layout.right'), () => editTabs((x) => moveItem(x.tabs[i].titles, at, at + 1)), at === titles.length - 1),
        h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.layout.take_out'), title: t('themes.layout.take_out'),
          onclick: (e) => { e.stopPropagation(); editTabs((x) => { x.tabs[i].titles = x.tabs[i].titles.filter((y) => y !== id); }); } }, icon('x'))));
      return dropTarget(c, (p) => editTabs((x) => { const l = x.tabs[i].titles.filter((y) => y !== p.game); l.splice(Math.max(0, l.indexOf(id)), 0, p.game); x.tabs[i].titles = l; }), (p) => !!p.game && p.game !== id);
    }) : h('p', { class: 'muted zt-empty', text: t('themes.layout.tabs.drop') }));
    const vis = switchEl(tb.visible !== false, (next, b) => { setSwitch(b, next); editTabs((x) => { x.tabs[i].visible = next; }); }, t('themes.layout.visible'));
    const el = h('div', { class: 'zt-fcard' },
      h('div', { class: 'zt-fhead' },
        h('button', { class: 'btn ghost icon zt-tglyph', type: 'button', 'aria-label': t('themes.layout.tabs.icon'), title: t('themes.layout.tabs.icon'), onclick: async () => {
          const code = await pickGlyph({ value: tb.icon });
          if (code) editTabs((x) => { x.tabs[i].icon = code; });
        } }, glyphEl),
        h('button', { class: 'zt-fname', type: 'button', onclick: async () => {
          const v = await promptSheet({ title: t('themes.layout.rename'), value: tb.name, max: 32, validate: (s) => (s.trim() ? '' : t('themes.layout.name.empty')) });
          if (v) editTabs((x) => { x.tabs[i].name = v.trim(); });
        } }, h('span', { class: 'ell', text: tb.name }), icon('brush')),
        h('span', { class: 'muted zt-fcnt', text: t('themes.layout.games_n', { n: titles.length }) }),
        h('label', { class: 'zt-inl' }, h('span', { class: 'muted', text: t('themes.layout.visible') }), vis),
        arrowBtn('up', t('themes.layout.up'), () => editTabs((x) => moveItem(x.tabs, i, i - 1)), i === 0),
        arrowBtn('down', t('themes.layout.down'), () => editTabs((x) => moveItem(x.tabs, i, i + 1)), i === tabs.length - 1),
        h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('common.delete'), title: t('common.delete'), onclick: async () => {
          if (await confirmSheet({ title: t('themes.layout.tabs.delete', { name: tb.name }), text: t('themes.layout.tabs.delete.text'), ok: t('common.delete'), danger: true }))
            { editTabs((x) => { x.tabs.splice(i, 1); }); freeSlotIcon(tb.slot); }
        } }, icon('trash'))),
      inner);
    return dropTarget(el, (p) => editTabs((x) => { if (!x.tabs[i].titles.includes(p.game)) x.tabs[i].titles.push(p.game); }), (p) => !!p.game);
  };
  const max = w.max || 0;
  const add = h('button', { class: 'btn tonal', type: 'button', disabled: tabs.length >= max || null, onclick: async () => {
    const name = await promptSheet({ title: t('themes.layout.tabs.new'), value: '', max: 32, validate: (s) => (s.trim() ? '' : t('themes.layout.name.empty')) });
    if (!name) return;
    const used = new Set(tabs.map((x) => x.slot));
    let slot = 0;
    while (used.has(slot)) slot++;
    editTabs((x) => { x.tabs.push({ slot, name: name.trim(), icon: '', visible: true, titles: [] }); });
    freeSlotIcon(slot);
  } }, icon('plus'), t('themes.layout.tabs.new'));
  // the theme's icon of each tab the bar really has, named as on the console (r3-tabs)
  const bar = consoleTabs(w, { games: t('themes.pv.games'), media: t('themes.pv.media') }).map((tb) => [tb, field(tb.icon)]).filter(([, f]) => f && f.supported);
  const looks = bar.length ? h('div', { class: 'list' }, bar.map(([tb, f]) => fieldRow(f, { title: tb.name }))) : null;
  return [
    helpNote(t('themes.layout.tabs.help')),
    h('p', { class: 'hdr', text: t('themes.layout.tabs.stock') }), stock,
    // before the game list, which is long on a phone
    looks ? [h('p', { class: 'hdr', text: t('themes.layout.tabs.icons', { name: ed.name }) }), helpNote(t('themes.layout.tabs.icons.help')), looks] : null,
    h('div', { class: 'zt-lhead' }, h('p', { class: 'hdr' }, t('themes.layout.tabs.ours'), ' ', mark()), h('span', { class: 'muted', text: t('themes.layout.tabs.max', { n: tabs.length, max }) }), add),
    h('div', { class: 'zt-lgrid' }, h('div', { class: 'zt-fcards' }, tabs.length ? tabs.map(card) : h('p', { class: 'muted zt-empty', text: t('themes.layout.tabs.empty') })),
      gamePool(() => true, { anySpace: true })),
  ];
}

// --- games order ★ -------------------------------------------------------------------------------------------------------

function orderSection() {
  if (!ed.layout) return skeletonRows(3, false);
  const pins = ed.layout.work.order[S.space];
  const list = h('div', { class: 'zt-olist' }, pins.length ? pins.map((id, i) => {
    const c = gameCard(id, h('span', { class: 'zt-gacts' },
      h('span', { class: 'zt-onum mono', text: String(i + 1) }),
      arrowBtn('up', t('themes.layout.up'), () => editLayout((L) => moveItem(L.order[S.space], i, i - 1)), i === 0),
      arrowBtn('down', t('themes.layout.down'), () => editLayout((L) => moveItem(L.order[S.space], i, i + 1)), i === pins.length - 1),
      h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.layout.unpin'), title: t('themes.layout.unpin'),
        onclick: (e) => { e.stopPropagation(); editLayout((L) => { L.order[S.space] = L.order[S.space].filter((x) => x !== id); }); } }, icon('x'))), { cls: 'wide' });
    return dropTarget(c, (p) => editLayout((L) => { const l = L.order[S.space].filter((x) => x !== p.game); l.splice(l.indexOf(id), 0, p.game); L.order[S.space] = l; }), (p) => !!p.game && p.game !== id);
  }) : h('p', { class: 'muted zt-empty', text: t('themes.layout.order.empty') }));
  dropTarget(list, (p) => editLayout((L) => { if (!L.order[S.space].includes(p.game)) L.order[S.space].push(p.game); }), (p) => !!p.game);
  return [helpNote(t('themes.layout.order.help')),
    h('div', { class: 'zt-lgrid' }, h('div', null, h('p', { class: 'hdr', text: t('themes.layout.order.pinned', { n: pins.length }) }), list,
      h('p', { class: 'muted zt-rest', text: t('themes.layout.order.rest') })),
    gamePool((id) => !pins.includes(id), { drop: (p) => editLayout((L) => { L.order[S.space] = L.order[S.space].filter((x) => x !== p.game); }) }))];
}

// --- folders -----------------------------------------------------------------------------------------------------------

const nameError = (e) => (e ? t('themes.layout.folder.err.' + e) : '');

async function folderIconSheet(i) {
  const L = ed.layout.work, f = L.folders[i];
  let covers = null;
  try { covers = await loadCovers(); } catch (e) { toastErr(e); }
  const own = ((covers && covers.folders) || []).filter((x) => !isMosaic(x.name));
  const input = h('input', { type: 'file', accept: '.png,image/png', class: 'sr' });
  let closeFn;
  const opt = (value, label, pic) => h('button', { class: 'row tap', type: 'button', role: 'radio', 'aria-checked': String(value === f.icon || (value === 'mosaic' && isMosaic(f.icon))),
    onclick: () => closeFn(value) }, pic || h('span', { class: 'ic' }, icon('files')), h('span', { class: 'tx' }, h('span', { class: 't', text: label })), icon('check', 'i chk'));
  const list = h('div', { class: 'list opts', role: 'radiogroup' },
    opt('', t('themes.layout.folder.icon.first'), f.titles[0] ? h('span', { class: 'zt-fthumb sq' }, h('img', { src: appIconUrl(f.titles[0]), alt: '' })) : null),
    opt('mosaic', t('themes.layout.folder.icon.mosaic'), h('span', { class: 'ic' }, icon('grid'))),
    own.map((x) => opt(x.name, x.name, h('span', { class: 'zt-fthumb sq' }, h('img', { src: folderIconUrl(x.name, x.modified), alt: '', loading: 'lazy' })))));
  input.addEventListener('change', () => { const file = input.files[0]; input.value = ''; if (file) closeFn({ file }); });
  const pick = await openSheet({ title: t('themes.layout.folder.icon'), body: h('div', null, list, h('label', { class: 'btn outline block', role: 'button', tabindex: '0', style: { marginTop: '1rem' },
    onclick: (e) => { e.preventDefault(); input.click(); } }, icon('upload'), t('themes.layout.folder.icon.upload')), input), onOpen: (c) => { closeFn = c; } });
  if (pick === undefined) return;
  if (pick && pick.file) {
    const name = safeName('own_' + pick.file.name.replace(/\.[^.]*$/, '')).slice(0, 70) + '.png';
    try {
      await sendFile('PUT', '/themes/covers/folders/' + encodeURIComponent(name), pick.file, { 'X-Replace': '1' }, null);
      await loadCovers(true);
      editLayout((x) => { x.folders[i].icon = name; });
      toast(t('upload.saved.toast', { name }), 'ok');
    } catch (e) { toastErr(e); }
    return;
  }
  if (pick === 'mosaic') {
    const nm = mosaicName(f, valueOf('foldersColor'), valueOf('foldersAlpha'));
    editLayout((x) => { x.folders[i].icon = nm; });
    try {
      const have = new Set(((ed.covers && ed.covers.folders) || []).map((x) => x.name));
      await ensureMosaic(ed.layout.work.folders[i], valueOf('foldersColor'), valueOf('foldersAlpha'), have);
      await loadCovers(true);
      notify();
    } catch (e) { toastErr(e); }
    return;
  }
  editLayout((x) => { x.folders[i].icon = pick; });
}

function folderCard(f, i) {
  const L = ed.layout.work;
  const pic = f.icon ? h('img', { src: folderIconUrl(f.icon), alt: '' }) : f.titles[0] ? h('img', { src: appIconUrl(f.titles[0]), alt: '' }) : icon('files');
  if (pic.tagName === 'IMG') pic.addEventListener('error', () => pic.replaceWith(icon('grid')), { once: true });
  const games = h('div', { class: 'zt-fgames' }, f.titles.length ? f.titles.map((id, at) => {
    const c = gameCard(id, h('span', { class: 'zt-gacts' },
      arrowBtn('left', t('themes.layout.left'), () => editLayout((x) => moveItem(x.folders[i].titles, at, at - 1)), at === 0),
      arrowBtn('right', t('themes.layout.right'), () => editLayout((x) => moveItem(x.folders[i].titles, at, at + 1)), at === f.titles.length - 1),
      h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.layout.take_out'), title: t('themes.layout.take_out'),
        onclick: (e) => { e.stopPropagation(); editLayout((x) => moveTitle(x, id, -1)); } }, icon('x'))));
    return dropTarget(c, (p) => editLayout((x) => moveTitle(x, p.game, i, id)), (p) => !!p.game && p.game !== id);
  }) : h('p', { class: 'muted zt-empty', text: t('themes.layout.folder.drop') }));
  const colour = f.color || '';
  const card = h('div', { class: 'zt-fcard' },
    h('div', { class: 'zt-fhead' },
      h('button', { class: 'zt-ficon', type: 'button', 'aria-label': t('themes.layout.folder.icon'), title: t('themes.layout.folder.icon'), onclick: () => folderIconSheet(i) }, pic),
      h('button', { class: 'zt-fname', type: 'button', onclick: async () => {
        const v = await promptSheet({ title: t('themes.layout.rename'), value: f.name, max: 40, validate: (s) => nameError(folderNameError(s, L.folders, f)) });
        if (v) editLayout((x) => { x.folders[i].name = v.trim(); });
      } }, h('span', { class: 'ell', text: f.name }), icon('brush')),
      h('span', { class: 'muted zt-fcnt', text: t('themes.layout.games_n', { n: f.titles.length }) }),
      h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.layout.folder.more'), title: t('themes.layout.folder.more'), onclick: () => folderMore(i) }, icon('dots')),
      h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('common.delete'), title: t('common.delete'), onclick: async () => {
        if (await confirmSheet({ title: t('themes.layout.folder.delete', { name: f.name }), text: t('themes.layout.folder.delete.text'), ok: t('common.delete'), danger: true }))
          editLayout((x) => { x.folders.splice(i, 1); });
      } }, icon('trash'))),
    h('div', { class: 'zt-fmeta muted' },
      h('span', { text: t('themes.layout.folder.pos', { n: f.pos == null ? t('themes.layout.folder.pos.theme', { n: valueOf('foldersPosition') }) : f.pos }) }),
      colour ? h('span', { class: 'swatch sm', style: { background: colour } }) : null,
      f.alpha != null ? h('span', { text: Math.round(f.alpha * 100) + '%' }) : null),
    games);
  return dropTarget(card, (p) => editLayout((x) => moveTitle(x, p.game, i)), (p) => !!p.game);
}

async function folderMore(i) {
  const f = ed.layout.work.folders[i];
  const pick = await chooseSheet({ title: f.name, options: [
    { value: 'pos', label: t('themes.layout.folder.pos.set'), sub: f.pos == null ? t('themes.layout.folder.pos.theme', { n: valueOf('foldersPosition') }) : String(f.pos) },
    { value: 'space', label: t('themes.layout.folder.space'), sub: f.space === 'media' ? t('themes.pv.media') : t('themes.pv.games') },
    { value: 'color', label: t('themes.layout.folder.colour'), sub: f.color || t('themes.layout.folder.theme') },
    { value: 'alpha', label: t('themes.layout.folder.alpha'), sub: f.alpha == null ? t('themes.layout.folder.theme') : Math.round(f.alpha * 100) + '%' },
  ] });
  if (pick === 'pos') {
    const v = await promptSheet({ title: t('themes.layout.folder.pos.set'), value: f.pos == null ? '' : String(f.pos), numeric: true, max: 3, hint: t('themes.layout.folder.pos.hint'),
      validate: (s) => (s === '' || (Number(s) >= 0 && Number(s) <= 100) ? '' : t('themes.layout.folder.pos.hint')) });
    if (v !== undefined) editLayout((x) => { x.folders[i].pos = v === '' ? null : Number(v); });
  } else if (pick === 'space') {
    editLayout((x) => { x.folders[i].space = f.space === 'media' ? 'game' : 'media'; });
  } else if (pick === 'color') {
    const c = await colourSheet(t('themes.layout.folder.colour'), f.color || '#24345a');
    if (c) editLayout((x) => { x.folders[i].color = c; });
  } else if (pick === 'alpha') {
    const v = await promptSheet({ title: t('themes.layout.folder.alpha'), value: f.alpha == null ? '' : String(Math.round(f.alpha * 100)), numeric: true, max: 3, hint: t('themes.layout.folder.alpha.hint'),
      validate: (s) => (s === '' || (Number(s) >= 0 && Number(s) <= 100) ? '' : t('themes.layout.folder.alpha.hint')) });
    if (v !== undefined) editLayout((x) => { x.folders[i].alpha = v === '' ? null : Number(v) / 100; });
  }
}

function foldersSection() {
  if (!ed.layout) return skeletonRows(3, false);
  const L = ed.layout.work;
  const inFolder = new Set(L.folders.flatMap((f) => f.titles));
  const mine = L.folders.map((f, i) => [f, i]).filter(([f]) => f.space === S.space);
  const add = h('button', { class: 'btn tonal', type: 'button', disabled: L.folders.length >= MAX_FOLDERS || null, onclick: async () => {
    const name = await promptSheet({ title: t('themes.layout.folder.new'), value: newFolderName(L.folders, t('themes.pv.folder')), max: 40, validate: (s) => nameError(folderNameError(s, L.folders)) });
    if (name) editLayout((x) => { x.folders.push({ name: name.trim(), space: S.space, pos: null, icon: '', color: '', alpha: null, titles: [] }); });
  } }, icon('plus'), t('themes.layout.folder.new'));
  const remake = h('button', { class: 'btn outline', type: 'button', onclick: async () => {
    editLayout((x) => { for (const f of x.folders) if (isMosaic(f.icon)) f.icon = mosaicName(f, valueOf('foldersColor'), valueOf('foldersAlpha')); });
    try { for (const fn of ed.beforeSave) await fn(); await loadCovers(true); notify(); toast(t('themes.layout.folder.remade'), 'ok'); } catch (e) { toastErr(e); }
  } }, icon('refresh'), t('themes.layout.folder.remake'));
  const defIcon = h('button', { class: 'btn outline', type: 'button', onclick: async () => {
    const covers = await loadCovers().catch(() => null);
    const own = ((covers && covers.folders) || []).filter((x) => !isMosaic(x.name));
    const v = await chooseSheet({ title: t('themes.layout.folder.default'), value: L.default_icon, options: [{ value: '', label: t('themes.layout.folder.icon.first') }, ...own.map((x) => ({ value: x.name, label: x.name }))] });
    if (v !== undefined) editLayout((x) => { x.default_icon = v; });
  } }, icon('image'), t('themes.layout.folder.default'));
  const looks = fieldList(ed.cat.fields.filter((f) => f.group === 'folders').map((f) => f.key).concat(['folderMenu']));
  return [helpNote(t('themes.layout.folder.help')),
    h('div', { class: 'zt-tools' }, add, remake, defIcon),
    h('div', { class: 'zt-lgrid' },
      h('div', { class: 'zt-fcards' }, mine.length ? mine.map(([f, i]) => folderCard(f, i)) : h('p', { class: 'muted zt-empty', text: t('themes.layout.folder.empty') })),
      gamePool((id) => !inFolder.has(id), { drop: (p) => editLayout((x) => moveTitle(x, p.game, -1)) })),
    looks ? [h('p', { class: 'hdr', text: t('themes.layout.folder.look', { name: ed.name }) }), looks] : null];
}

// --- the page ----------------------------------------------------------------------------------------------------------

export function layoutPage(section) {
  if (SECTIONS.includes(section)) S.section = section;
  const box = h('div', { class: 'zt-layout' });
  const banner = h('div', { class: 'zt-pickbar', hidden: true });
  const body = h('div');
  const labels = { tabs: [t('themes.layout.tabs'), true], order: [t('themes.layout.order'), true], folders: [t('themes.layout.folders'), false] };
  const seg = h('div', { class: 'chips zt-subtabs', role: 'tablist' }, SECTIONS.map((s) => h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(s === S.section),
    onclick: () => { S.section = s; unpick(); paint(); } }, labels[s][0], labels[s][1] ? [' ', mark()] : null)));
  const paint = () => {
    for (const b of seg.children) b.setAttribute('aria-selected', String(b.textContent.startsWith(labels[S.section][0])));
    clear(body, S.section === 'tabs' ? tabsSection() : S.section === 'order' ? orderSection() : foldersSection());
  };
  const offPick = onPick((p) => {
    if (!box.isConnected) { offPick(); return; }
    banner.hidden = !p;
    if (p) clear(banner, icon('pointer'), h('span', { class: 'ell', text: t('themes.layout.picked', { name: p.label || '' }) }),
      h('button', { class: 'btn ghost sm', type: 'button', onclick: unpick }, t('common.cancel')));
  });
  watch(box, (kind) => { if (kind !== 'soft') { const y = window.scrollY; paint(); window.scrollTo(0, y); } });
  clear(box, h('h1', { class: 'zt-ph', text: t('themes.page.layout') }), seg, banner, body);
  paint();
  Promise.all([loadGames().catch((e) => toastErr(e)), loadLayout().catch((e) => toastErr(e)), loadTabs(), loadCovers().catch(() => null)])
    .then(() => { if (box.isConnected) paint(); });
  if (pickedNow()) unpick();
  return box;
}
