/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Themes editor (#/console/themes/edit/<name>/<page>), themes contract r2 section 7: Zhi's editor pages in our look. Desktop:
// a page list on the left (icon, name, one line), the page in the middle; phones: one sticky row of page chips. Screen = the
// live Home preview, Layout = folders, game order, tabs and favourites, Pictures = covers and backgrounds per game, Tools =
// log, code, about; the other pages are the catalog's fields by group (GET /themes/fields), with a search over every field
// and an Advanced switch. The header exports the file or a pack (showing what goes in), imports over this theme, duplicates
// it. One Save bar for everything changed (theme values, layout, tabs, favourites); Undo/Redo over all of it.
import { h, icon, clear, switchEl, setSwitch, errorState, skeletonRows } from '../../../ui/dom.js';
import { pageHead, helpNote } from '../../../ui/kit.js';
import { post, enc } from '../../../api.js';
import { go } from '../../../router.js';
import { toast, toastErr } from '../../../ui/toast.js';
import { openSheet, confirmSheet, promptSheet } from '../../../ui/sheet.js';
import { t, has } from '../../../i18n.js';
import { creditBar, crumb, toList, mark, withMark, fieldLabel, groupLabel, sendFile, lsGet, lsSet, CREDIT, ZHI_URL } from './common.js';
import { ed, values, loadTheme, watch, saveAll, discardAll, dirtyCount, undo, redo, field, themeChanged as stateThemeChanged } from './state.js';
import { PAGES, pageSections, searchFields, packFiles, ICON_GROUPS, ADV_ONLY } from './pages.js';
import { fieldRow, fieldList } from './fields.js';
import { iconValue } from './icons.js';
import { screenPage, undoKeys } from './preview.js';
import { layoutPage } from './layout.js';
import { picturesPage } from './pictures.js';
import { codePage } from './code.js';
import { logBody } from './extra.js';

export { stateThemeChanged as themeChanged };
const ADV = 'ak.themes.advanced';
const advanced = () => lsGet(ADV) === '1';
let query = '';

const pageLabel = (id) => t('themes.page.' + id);
const pageDesc = (id) => (has('themes.page.' + id + '.desc') ? t('themes.page.' + id + '.desc') : '');

// --- field pages ---------------------------------------------------------------------------------------------------------

function keptCard() {
  const deferred = ed.cat.fields.filter((f) => !f.supported && !f.personal);
  const byGroup = new Map();
  for (const f of deferred) (byGroup.get(f.group) || byGroup.set(f.group, []).get(f.group)).push(f.key);
  return h('details', { class: 'zt-kept' },
    h('summary', null, icon('box'), h('span', { text: t('themes.ed.kept', { n: deferred.length }) })),
    h('p', { class: 'muted', text: t('themes.ed.kept.text') }),
    [...byGroup].map(([g, keys]) => h('div', { class: 'zt-kg' }, h('p', { class: 'zt-kgt', text: groupLabel(g) }), h('p', { class: 'mono zt-keys', text: keys.join(' ') }))),
    ed.theme.kept && ed.theme.kept.length ? h('div', { class: 'zt-kg' }, h('p', { class: 'zt-kgt', text: t('themes.ed.unknown', { n: ed.theme.kept.length }) }),
      h('p', { class: 'mono zt-keys', text: ed.theme.kept.join(' ') })) : null,
    Object.keys(ed.theme.tokens || {}).length ? h('div', { class: 'zt-kg' }, h('p', { class: 'zt-kgt', text: t('themes.ed.tokens', { n: Object.keys(ed.theme.tokens).length }) })) : null);
}

// Zhi's icon strip (Top bar): one button per top-bar icon; each opens its own fields.
function iconStrip() {
  const c = values();
  const groups = ICON_GROUPS.filter((g) => g.keys.some((k) => field(k) && field(k).supported));
  if (!groups.length) return null;
  return h('div', { class: 'zt-istrip' }, groups.map((g) => {
    const off = g.on ? !c[g.on] : !!c[g.hide];
    const pic = iconValue(ed.name, g.sym ? c[g.sym] : '', 30, 'currentColor', g.id) || icon('user');
    return h('button', { class: 'zt-ibtn' + (off ? ' off' : ''), type: 'button', onclick: () => openSheet({ title: t('themes.el.' + g.id), body: fieldList(g.keys) || h('p', { class: 'muted', text: t('themes.ed.none') }),
      onOpen: (close, sheet) => { const w = watch(sheet, (kind) => { if (kind !== 'soft') { const sb = sheet.querySelector('.sb'); if (sb) clear(sb, fieldList(g.keys)); } }); void w; } }) },
    h('span', { class: 'zt-ipic' }, pic), h('span', { class: 'zt-iname', text: t('themes.el.' + g.id) }),
    h('span', { class: 'zt-istate', text: g.on ? (off ? t('common.off') : t('themes.ed.on')) : (off ? t('themes.pv.hidden') : t('themes.ed.shown')) }));
  }));
}

function sectionsView(pageId) {
  const strip = pageId === 'top' ? new Set(ICON_GROUPS.flatMap((g) => g.keys)) : null;
  const secs = pageSections(ed.cat.fields, ed.map, pageId, { advanced: advanced() });
  const out = [];
  if (pageId === 'aniketos') out.push(helpNote(t('themes.ed.ours_note')));
  if (pageId === 'top') out.push(iconStrip());
  for (const s of secs) {
    const list = s.fields.filter((f) => !strip || !strip.has(f.key));
    if (!list.length) continue;
    const ours = list.every((f) => f.ours);
    out.push(h('section', { class: 'zt-sec' }, h('h2', { class: 'zt-gh' }, groupLabel(s.group), ours ? [' ', mark()] : null),
      h('div', { class: 'list' }, list.map((f) => fieldRow(f)))));
  }
  if (pageId === 'extras') out.push(keptCard());
  if (!out.filter(Boolean).length) out.push(h('div', { class: 'list' }, h('div', { class: 'row info c' }, h('span', { class: 'tx' }, h('span', { class: 't', text: t('themes.ed.none') })))));
  return out;
}

function searchView() {
  const hits = searchFields(ed.cat.fields, ed.map, query, fieldLabel).filter((x) => advanced() || !ADV_ONLY.test(x.field.key));
  if (!hits.length) return [h('div', { class: 'list' }, h('div', { class: 'row info c' }, h('span', { class: 'tx' }, h('span', { class: 't', text: t('common.no_matches') }))))];
  const byPage = new Map();
  for (const x of hits) (byPage.get(x.page) || byPage.set(x.page, []).get(x.page)).push(x.field);
  return [...byPage].map(([p, list]) => h('section', { class: 'zt-sec' }, h('h2', { class: 'zt-gh' },
    h('button', { class: 'zt-glink', type: 'button', onclick: () => { query = ''; go('console', 'themes', 'edit', ed.name, p); } }, pageLabel(p), icon('chev'))),
  h('div', { class: 'list' }, list.map((f) => fieldRow(f)))));
}

// --- tools ---------------------------------------------------------------------------------------------------------------

function aboutCard() {
  return h('div', { class: 'zt-about' },
    h('p', { class: 'zt-abt' }, h('a', { href: ZHI_URL, target: '_blank', rel: 'noopener noreferrer', text: CREDIT })),
    h('p', { text: t('themes.about.text') }),
    h('p', { class: 'muted', text: t('themes.about.licence') }),
    h('p', { class: 'muted' }, mark(), ' ', t('themes.mark.legend').replace(/^★\s*/, '')));
}

function toolsPage(sub) {
  const which = ['log', 'code', 'about'].includes(sub) ? sub : 'log';
  const seg = h('div', { class: 'chips zt-subtabs' }, ['log', 'code', 'about'].map((s) => h('button', { class: 'chip', type: 'button', 'aria-selected': String(s === which),
    onclick: () => { toolSub = s; paintRoute(); } }, t('themes.tools.' + s))));
  const body = which === 'log' ? logBody() : which === 'code' ? codePage(ed.name) : aboutCard();
  return [seg, body];
}
let toolSub = 'log';
let paintRoute = () => {};

// --- header actions --------------------------------------------------------------------------------------------------

function download(path) {
  const a = h('a', { href: '/api/v1' + path, download: '' });
  document.body.append(a);
  a.click();
  a.remove();
}

async function exportPack() {
  const files = packFiles(ed.cat.fields, ed.theme.values);
  const body = h('div', null,
    h('p', { class: 'muted', text: t('themes.pack.text') }),
    h('div', { class: 'list' },
      h('div', { class: 'row' }, h('span', { class: 'ic' }, icon('file')), h('span', { class: 'tx' }, h('span', { class: 't mono', text: 'theme.ztheme' }), h('span', { class: 's', text: t('themes.pack.theme') }))),
      h('div', { class: 'row' }, h('span', { class: 'ic' }, icon('file')), h('span', { class: 'tx' }, h('span', { class: 't mono', text: 'zhitheme.json' }), h('span', { class: 's', text: t('themes.pack.info') }))),
      files.map((f) => h('div', { class: 'row' }, h('span', { class: 'ic' }, icon(f.kind === 'fonts' ? 'file' : 'image')),
        h('span', { class: 'tx' }, h('span', { class: 't mono', text: f.path }), h('span', { class: 's', text: t('themes.kind.' + f.kind) }))))),
    files.length ? null : h('p', { class: 'muted', style: { marginTop: '.75rem' }, text: t('themes.pack.nofiles') }),
    ed.pending.size ? helpNote(t('themes.pack.unsaved')) : null,
    h('p', { class: 'muted', style: { marginTop: '.75rem' }, text: t('themes.pack.personal') }));
  if (await openSheet({ title: t('themes.act.export_pack'), body, actions: [{ label: t('common.download'), cls: 'primary', value: true }, { label: t('common.cancel'), cls: 'outline', value: false }] }))
    download('/themes/' + enc(ed.name) + '/pack');
}

function importOver() {
  const input = h('input', { type: 'file', accept: '.ztheme,.zip,.txt,.js', class: 'sr' });
  input.addEventListener('change', async () => {
    const f = input.files[0];
    input.remove();
    if (!f) return;
    if (!(await confirmSheet({ title: t('themes.ed.import_over'), text: t('themes.ed.import_over.text', { name: ed.name, file: f.name }), ok: t('common.replace'), danger: true }))) return;
    try {
      const r = await sendFile('POST', '/themes/import?name=' + enc(ed.name), f, { 'X-Replace': '1' }, null);
      const rep = r.report || {};
      toast(t('themes.import.done', { name: r.name, files: rep.files || 0 }), 'ok', 4200);
      stateThemeChanged(ed.name);
      discardAll();
      paintRoute(true);
    } catch (e) { toastErr(e); }
  });
  document.body.append(input);
  input.click();
}

async function duplicate() {
  const NAME_RE = /^[A-Za-z0-9_][A-Za-z0-9._-]{0,39}$/;
  const to = await promptSheet({ title: t('themes.act.duplicate'), value: ed.name + '-copy', ok: t('themes.act.duplicate'), max: 40, hint: t('themes.name.rule'),
    validate: (v) => (NAME_RE.test(v) ? '' : t('themes.name.rule')) });
  if (!to) return;
  try { await post('/themes', { name: to, from: ed.name }); toast(t('themes.made', { name: to }), 'ok'); go('console', 'themes', 'edit', to); } catch (e) { toastErr(e); }
}

// --- the page --------------------------------------------------------------------------------------------------------

// opts.standalone = #/console/themes/layout or /pictures: one page of the active theme, no page list.
export function editorView(name, pageArg, sub, opts = {}) {
  const narrow = () => window.matchMedia('(max-width: 899px)').matches;
  let pageId = PAGES.some((p) => p.id === pageArg) ? pageArg : narrow() ? 'background' : 'screen';
  if (pageId === 'tools' && sub) toolSub = sub;
  const head = pageHead({ title: name, sub: ' ', acts: h('div', { class: 'zt-hacts' },
    h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('themes.act.export_file'), title: t('themes.act.export_file'), onclick: () => download('/themes/' + enc(name) + '/file') }, icon('download')),
    h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('themes.act.export_pack'), title: t('themes.act.export_pack'), onclick: exportPack }, icon('package')),
    h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('themes.ed.import_over'), title: t('themes.ed.import_over'), onclick: importOver }, icon('upload')),
    h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('themes.act.duplicate'), title: t('themes.act.duplicate'), onclick: duplicate }, icon('copy'))) });
  const lead = head.querySelector('.lead');
  const nav = h('nav', { class: 'zt-pages', 'aria-label': t('themes.ed.pages') });
  const tools = h('div', { class: 'zt-ftools' });
  const main = h('div', { class: 'zt-main' }, skeletonRows(6, true));
  const bar = h('div', { class: 'zt-save', hidden: true });
  const body = h('div', { class: 'zt-ed' + (opts.standalone ? ' solo' : '') }, opts.standalone ? null : nav, h('div', { class: 'zt-col' }, tools, main));
  if (opts.standalone) { head.querySelector('h1').textContent = pageLabel(pageId); head.querySelector('.zt-hacts').remove(); }
  const box = h('div', { class: 'zt-edpage' }, crumb(t('themes.title'), toList), creditBar(), head, body, bar);

  const paintNav = () => {
    clear(nav, PAGES.map((p) => {
      const sel = p.id === pageId && !query;
      return h('button', { class: 'zt-pg', type: 'button', 'aria-current': sel ? 'page' : null, 'aria-selected': String(sel),
        onclick: () => { query = ''; if (p.id === pageId) paintRoute(); else go('console', 'themes', 'edit', name, p.id); } },
      icon(p.icon), h('span', { class: 'zt-pgt' }, h('span', { class: 'zt-pgl' }, withMark(pageLabel(p.id), p.ours)), pageDesc(p.id) ? h('span', { class: 'zt-pgd', text: pageDesc(p.id) }) : null));
    }));
    const cur = nav.querySelector('[aria-selected=true]');
    if (cur && nav.scrollWidth > nav.clientWidth) nav.scrollLeft = Math.max(0, cur.offsetLeft - 16);
  };
  const fieldsPage = () => !['screen', 'layout', 'pictures', 'tools'].includes(pageId) || query;
  const paintTools = () => {
    const search = h('input', { class: 'field zt-search', type: 'search', placeholder: t('themes.ed.search'), 'aria-label': t('themes.ed.search'), autocomplete: 'off', spellcheck: 'false' });
    search.value = query;
    search.addEventListener('input', () => { query = search.value; paintNav(); paintMain(); });
    const adv = switchEl(advanced(), (next, b) => { setSwitch(b, next); lsSet(ADV, next ? '1' : null); paintMain(); }, t('themes.ed.advanced'));
    clear(tools, h('div', { class: 'zt-ftbar' }, search, h('label', { class: 'zt-adv' }, h('span', { text: t('themes.ed.advanced') }), adv)));
  };
  const paintMain = () => {
    const y = window.scrollY;
    if (query) clear(main, searchView());
    else if (pageId === 'screen') clear(main, screenPage());
    else if (pageId === 'layout') clear(main, layoutPage(sub));
    else if (pageId === 'pictures') clear(main, picturesPage());
    else if (pageId === 'tools') clear(main, toolsPage(toolSub));
    else clear(main, h('h1', { class: 'zt-ph', text: pageLabel(pageId) }, pageId === 'aniketos' ? [' ', mark()] : null), sectionsView(pageId));
    window.scrollTo(0, y);
  };
  const paintBar = () => {
    lead.textContent = opts.standalone ? t('themes.layout.personal', { name }) : ed.theme.active ? t('themes.ed.in_use') : t('themes.ed.not_in_use');
    const n = dirtyCount();
    bar.hidden = !n;
    if (!n) return;
    clear(bar,
      h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.ed.undo'), title: t('themes.ed.undo'), disabled: !ed.undo.length || null, onclick: undo }, icon('back')),
      h('button', { class: 'btn ghost icon sm zt-flip', type: 'button', 'aria-label': t('themes.ed.redo'), title: t('themes.ed.redo'), disabled: !ed.redo.length || null, onclick: redo }, icon('back')),
      h('span', { class: 'zt-n', text: t('themes.ed.unsaved', { n }) }),
      h('button', { class: 'btn ghost sm', type: 'button', onclick: async () => {
        if (await confirmSheet({ title: t('themes.ed.discard'), text: t('themes.ed.discard.text'), ok: t('themes.ed.discard'), danger: true })) discardAll();
      } }, t('themes.ed.discard')),
      ed.theme.active ? null : h('button', { class: 'btn outline sm', type: 'button', onclick: () => save(true) }, t('themes.ed.save_apply')),
      h('button', { class: 'btn primary sm', type: 'button', onclick: () => save(false) }, icon('save'), ed.theme.active ? t('themes.ed.save_apply') : t('common.save')));
  };
  const save = async (apply) => {
    try {
      const r = await saveAll(apply);
      if (r.merged) toast(t('themes.ed.merged'), '', 4200);
      toast(apply ? t('themes.ed.saved_applied') : r.reloaded ? t('themes.ed.saved_reloaded') : t('themes.ed.saved'), 'ok');
      paintMain();
    } catch (e) { toastErr(e); }
  };
  paintRoute = (reload) => {
    if (reload) { loadTheme(name).then(() => paintRoute(), (e) => clear(main, h('div', { class: 'list' }, errorState(e, toList)))); return; }
    paintNav();
    if (fieldsPage()) paintTools(); else clear(tools);
    paintMain();
    paintBar();
  };
  watch(box, (kind) => {
    if (!ed.theme) return;
    paintBar();
    if (kind !== 'soft' && kind !== 'select' && fieldsPage()) paintMain();
  });
  const keys = (ev) => { if (!box.isConnected) { document.removeEventListener('keydown', keys); return; } undoKeys(ev); };
  document.addEventListener('keydown', keys);
  window.addEventListener('beforeunload', (ev) => { if (box.isConnected && dirtyCount()) { ev.preventDefault(); ev.returnValue = ''; } }, { once: true });
  loadTheme(name).then(() => paintRoute(), (e) => clear(main, h('div', { class: 'list' }, errorState(e, toList))));
  return box;
}
