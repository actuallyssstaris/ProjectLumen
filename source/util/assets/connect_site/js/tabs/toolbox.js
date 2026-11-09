// Toolbox: renders the same system_settings XML the PS5 Settings app gets, 1:1.
// Route: #/toolbox/<resource|group>/... where a segment ending in ".xml" (or "root")
// opens a resource and any other segment opens a nested setting_list of it.
import { h, icon, clear, row, switchEl, setSwitch, skeletonRows, errorState, empty, debounce } from '../ui/dom.js';
import { get, post, patch, enc } from '../api.js';
import { go, up } from '../router.js';
import { on } from '../sse.js';
import { toast, toastErr } from '../ui/toast.js';
import { chooseSheet, promptSheet, confirmSheet, openSheet } from '../ui/sheet.js';
import { withApproval } from '../ui/approve.js';
import { JOB_ROWS, runJobRow } from '../ui/jobs.js';
import { pageHead, sectionLabel } from '../ui/kit.js';
import { t } from '../i18n.js';

let root, stage, crumb;
const cache = new Map(); // resource -> {doc, unsafe:Set, confirm:Set}
let route = [], busy = 0, seq = 0;

const isRes = (s) => s === 'root' || /\.xml$/i.test(s);
const blank = (s) => !s || !s.replace(/[\s　]/g, '');

function where(rest) {
  let res = 'root', groups = [];
  rest.forEach((s) => { if (isRes(s)) { res = s; groups = []; } else groups.push(s); });
  return { res, groups };
}

function parse(data) {
  const doc = new DOMParser().parseFromString(data.xml || '', 'application/xml');
  if (doc.querySelector('parsererror')) throw Object.assign(new Error(t('toolbox.bad_xml')), { code: 'bad_xml' });
  // unsafe = console only; trusted rows need a PIN or TV approval (the 403 is handled by withApproval).
  return { xml: data.xml, doc, unsafe: new Set(data.unsafe || []), confirm: new Set(data.confirm || []), disconnects: new Set(data.disconnects || []) };
}

function findNode(doc, groups) {
  let node = doc.querySelector('system_settings > setting_list') || doc.documentElement;
  for (const id of groups) {
    const next = [...node.children].find((c) => c.tagName === 'setting_list' && c.getAttribute('id') === id);
    if (!next) return null;
    node = next;
  }
  return node;
}

const A = (n, k) => n.getAttribute(k) || '';

// The PS5 row icon (icon=".../assets/icon_xml_<name>.png") as the console serves it to the site: <name>.svg,
// except the two that have no SVG source (S2's table in docs/remote-api.md).
const PNG_ONLY = new Set(['monitor', 'network']);
const iconUrl = (n) => { const m = /icon_xml_(\w+)\.\w+$/.exec(A(n, 'icon')); return m ? `/icons/toolbox/${m[1]}.${PNG_ONLY.has(m[1]) ? 'png' : 'svg'}` : null; };

function onPs5() { toast(t('toolbox.on_ps5'), '', 3800); }

// One request per row; returns the fresh page or throws (caller rolls back).
// A row that opens or closes pages on the TV (Keyboard & mouse add/delete) says where to go instead.
async function press(res, id, value) {
  busy++;
  try {
    const data = await withApproval(() => post(`/toolbox/pages/${enc(res)}/rows/${enc(id)}`, { value: String(value) }));
    if (data && data.xml) cache.set(res, parse(data));
    if (data && data.open) go('toolbox', ...route, data.open);
    if (data && data.back) {
      const keep = route.slice(0, Math.max(0, route.length - data.back));
      route.slice(keep.length).forEach((s) => cache.delete(s));
      go('toolbox', ...keep);
    }
    return data;
  } finally { busy--; }
}

async function askConfirm(node, page) {
  const id = A(node, 'id'), text = A(node, 'confirm'), cut = page.disconnects.has(id);
  if (!text && !page.confirm.has(id) && !cut) return true;
  const [ok, cancel] = (A(node, 'confirm_phrase') || '').split(',');
  return confirmSheet({ title: A(node, 'title') || t('toolbox.sure'), ok: ok || t('common.continue'), cancel: cancel || t('common.cancel'), danger: true,
    text: (text || t('toolbox.runs_now')) + (cut ? ' ' + t('toolbox.disconnects') : '') });
}

// Connect > Hidden games: a switch per installed title (PATCH /presence/hidden); Discord shows a hidden
// game only as "Playing on PS5". The row's own press (on the TV too) shows them all again.
async function hiddenGames(node, ctx) {
  let apps, hidden;
  try { [apps, hidden] = await Promise.all([get('/apps'), get('/presence/hidden')]); } catch (e) { toastErr(e); return; }
  const on = new Set((hidden && hidden.hidden) || []);
  const rows = ((apps && apps.items) || []).map((a) => {
    const sw = switchEl(on.has(a.title_id), async (next, el) => {
      setSwitch(el, next);
      try { await patch('/presence/hidden', { title_id: a.title_id, hidden: next }); }
      catch (e) { setSwitch(el, !next); toastErr(e); }
    }, a.title || a.title_id);
    return row({ t: a.title || a.title_id, s: a.title_id, img: `/api/v1/apps/${enc(a.title_id)}/icon`, ic: 'box', end: sw, tap: () => sw.click() });
  });
  await openSheet({ title: A(node, 'title'), text: t('toolbox.discord.text', { n: (hidden && hidden.max) || 20 }),
    body: rows.length ? h('div', { class: 'list' }, rows) : empty('info', t('toolbox.discord.none'), '') });
  ctx.refresh();
  load('none', true); // the row's count
}

function buildRow(node, ctx) {
  const tag = node.tagName, id = A(node, 'id'), title = A(node, 'title'), sub = A(node, 'second_title'), desc = A(node, 'description');
  const unsafe = ctx.page.unsafe.has(id);
  const base = { t: title, s: sub, d: desc, img: iconUrl(node), ic: iconUrl(node) ? 'box' : null, attrs: { 'data-id': id } };
  if (JOB_ROWS[id]) return row({ ...base, tap: () => runJobRow(id), end: icon('chev', 'i chev') });
  if (id === 'id_discord_hidden') return row({ ...base, tap: () => hiddenGames(node, ctx), end: icon('chev', 'i chev') });
  if (unsafe && tag !== 'label' && tag !== 'setting_list') {
    return row({ ...base, cls: 'dis', tap: onPs5, end: h('span', { class: 'pill on-ps5' }, icon('tv'), t('common.on_ps5')) });
  }
  switch (tag) {
    case 'setting_list':
      return row({ ...base, tap: () => go('toolbox', ...route, id), end: icon('chev', 'i chev') });
    case 'link':
      return row({ ...base, tap: () => go('toolbox', ...route, A(node, 'file')), end: icon('chev', 'i chev') });
    case 'toggle_switch': {
      const on = A(node, 'value') === '1' || A(node, 'value') === 'true';
      let el;
      const flip = async (next, sw) => {
        if (!(await askConfirm(node, ctx.page))) return;
        setSwitch(sw, next);
        el.classList.add('busy');
        try { await press(ctx.res, id, next ? '1' : '0'); ctx.refresh(); }
        catch (e) { setSwitch(sw, !next); toastErr(e); }
        finally { el.classList.remove('busy'); }
      };
      const sw = switchEl(on, flip, title);
      el = row({ ...base, tap: () => flip(sw.getAttribute('aria-checked') !== 'true', sw), end: sw });
      return el;
    }
    case 'list': {
      const items = [...node.children].filter((c) => c.tagName === 'list_item').map((c) => ({ label: A(c, 'title'), value: A(c, 'value') }));
      const cur = A(node, 'value');
      const label = (v) => (items.find((i) => i.value === v) || {}).label || v;
      const v = h('span', { class: 'v', text: label(cur) });
      const el = row({ ...base, end: [v, icon('chev', 'i chev')], tap: async () => {
        const pick = await chooseSheet({ title, text: sub, options: items, value: cur });
        if (pick === undefined || pick === cur) return;
        if (!(await askConfirm(node, ctx.page))) return;
        v.textContent = label(pick);
        el.classList.add('busy');
        try { await press(ctx.res, id, pick); ctx.refresh(); }
        catch (e) { v.textContent = label(cur); toastErr(e); }
        finally { el.classList.remove('busy'); }
      } });
      return el;
    }
    case 'text_field': {
      const cur = A(node, 'value'), kb = A(node, 'keyboard_type');
      const secret = /pass/i.test(kb);
      const v = h('span', { class: 'v mono', text: secret && cur ? '••••' : cur || '–' });
      const el = row({ ...base, end: [v, icon('chev', 'i chev')], tap: async () => {
        const min = Number(A(node, 'min_length')) || 0, max = Number(A(node, 'max_length')) || 0;
        const next = await promptSheet({ title, text: desc || sub, value: secret ? '' : cur, numeric: /num/i.test(kb), min: min || null, max: max || null,
          hint: max ? t(`toolbox.len.${/num/i.test(kb) ? 'digits' : 'chars'}${min ? '.range' : ''}`, { min, n: max }) : '' });
        if (next === undefined || next === cur) return;
        if (!(await askConfirm(node, ctx.page))) return;
        v.textContent = secret && next ? '••••' : next || '–';
        el.classList.add('busy');
        try { await press(ctx.res, id, next); ctx.refresh(); }
        catch (e) { v.textContent = secret && cur ? '••••' : cur || '–'; toastErr(e); }
        finally { el.classList.remove('busy'); }
      } });
      return el;
    }
    case 'button': {
      const el = row({ ...base, tap: async () => {
        if (!(await askConfirm(node, ctx.page))) return;
        el.classList.add('busy');
        try { await press(ctx.res, id, ''); toast(title, 'ok'); ctx.refresh(); }
        catch (e) { toastErr(e); }
        finally { el.classList.remove('busy'); }
      }, end: icon('chev', 'i chev') });
      return el;
    }
    case 'label':
      if (blank(title) && blank(sub)) return null;
      return row({ ...base, cls: 'info' + (A(node, 'style') === 'center' ? ' c' : '') });
    default:
      return null; // user_custom (native card), option menus: TV only
  }
}

function renderBody(node, ctx) {
  const out = [];
  let card = null;
  for (const child of node.children) {
    const centred = child.tagName === 'label' && (A(child, 'style') === 'center' || /^★/.test(A(child, 'title')));
    if (centred && !blank(A(child, 'title'))) {
      card = null;
      out.push(sectionLabel(A(child, 'title').replace(/★/g, '').trim()));
      continue;
    }
    const el = buildRow(child, ctx);
    if (!el) continue;
    if (!card) { card = h('div', { class: 'list' }); out.push(card); }
    card.append(el);
  }
  return out.length ? out : [empty('info', t('common.nothing_here'), t('toolbox.empty'))];
}

function titleOf(doc, groups) {
  const top = findNode(doc, []);
  const names = [A(top, 'title').replace(/★/g, '').trim() || t('tab.toolbox')];
  let node = top;
  for (const id of groups) {
    node = [...node.children].find((c) => c.tagName === 'setting_list' && A(c, 'id') === id);
    if (!node) break;
    names.push(A(node, 'title'));
  }
  return names;
}

function header(names) {
  const depth = route.length;
  clear(crumb,
    depth ? h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: up, 'aria-label': t('common.back') }, icon('back'), t('common.back')),
      h('span', { class: 'path', text: names.slice(0, -1).join(' / ') })) : null,
    pageHead({ title: names[names.length - 1] || t('tab.toolbox') }));
}

function draw(dir, animate = true) {
  const { res, groups } = where(route);
  const page = cache.get(res);
  if (!page) return;
  const node = findNode(page.doc, groups);
  const names = titleOf(page.doc, groups);
  header(names);
  const ctx = { res, page, refresh: () => draw(dir, false) };
  const pg = h('div', { class: 'pg' + (animate && dir === 'back' ? ' back' : '') },
    node ? renderBody(node, ctx) : [empty('info', t('toolbox.changed'), t('toolbox.changed.text'), h('button', { class: 'btn outline', type: 'button', onclick: up }, t('common.go_back')))]);
  if (!animate) pg.style.animation = 'none';
  clear(stage, pg);
}

async function load(dir, quiet) {
  const { res } = where(route);
  const mine = ++seq, had = cache.has(res);
  const keep = dir === 'tab' && had && stage.firstChild;
  if (keep) quiet = true;
  else if (!had) {
    header([t('tab.toolbox'), route.length ? '' : t('tab.toolbox')]);
    clear(stage, h('div', { class: 'pg' }, skeletonRows(6)));
  } else draw(dir, !quiet);
  try {
    const data = await get(`/toolbox/pages/${enc(res)}`);
    if (mine !== seq || busy) return;
    if (had && cache.get(res).xml === data.xml) return; // unchanged: keep the drawn page (and its animation)
    cache.set(res, parse(data));
    draw(dir, !had);
  } catch (e) {
    if (mine !== seq) return;
    if (!had) clear(stage, errorState(e, () => load(dir)));
    else if (!quiet) toastErr(e);
  }
}

const refetch = debounce(() => { if (!busy && root.classList.contains('on')) load('none', true); }, 350);

export default {
  id: 'toolbox', icon: 'wrench',
  mount(el) {
    root = el;
    crumb = h('div');
    stage = h('div', { class: 'stage' });
    el.append(crumb, stage);
    on('changed', (d) => { if (!d.domain || d.domain === 'toolbox') refetch(); });
    on('resync', refetch);
  },
  route(rest, dir) {
    route = rest;
    load(dir);
  },
};
