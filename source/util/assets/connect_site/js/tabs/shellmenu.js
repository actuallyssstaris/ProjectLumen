// Shell Menu: renders the page JSON the ShellUI exports (types submenu, toggle, slider,
// choice, colour, action, value, position) and applies changes through the same code the menu uses.
// Folder rows with an "upload" object become upload cards (POST /shellmenu/media/{kind}).
// Route: #/shellmenu/<page>/<page>/... (each segment is a submenu target).
// shellView() draws these pages anywhere (the Console tab's #/console/sm/...), shellRows() puts a page's rows into a list.
import { h, icon, clear, row, switchEl, setSwitch, skeletonRows, errorState, empty, debounce } from '../ui/dom.js';
import { t, fmtBytes } from '../i18n.js';
import { get, post, enc } from '../api.js';
import { go, up } from '../router.js';
import { on } from '../sse.js';
import { toast, toastErr } from '../ui/toast.js';
import { chooseSheet, confirmSheet, promptSheet, openSheet } from '../ui/sheet.js';
import { colourSheet } from '../ui/colour.js';
import { withApproval, requestApproval } from '../ui/approve.js';
import { pageHead, sectionLabel, helpNote } from '../ui/kit.js';
import { pickGlyph } from '../ui/glyphpicker.js';
import { glyph } from '../ui/ps5icons.js';
import { bigUploadCard } from './payloads/bigupload.js';

let busy = 0;
const cache = new Map(); // page -> {raw, data}
const titles = new Map(); // page -> title, for the breadcrumb
const views = new Set(); // shellView() and shellRows() painters, refreshed on SSE while their tab is shown

function onPs5() { toast(t('sm.on_ps5'), '', 3800); }

// Fetches a page into the cache; true when it changed.
export async function getPage(page) {
  const data = await get(`/shellmenu/pages/${enc(page)}`);
  const raw = JSON.stringify(data), c = cache.get(page);
  if (c && c.raw === raw) return false;
  cache.set(page, { raw, data });
  return true;
}
export const cachedPage = (page) => (cache.get(page) || {}).data;

// ctx = {page, refresh(), reload(uploaded?), open(target, title)}: what a row needs from the view drawing it.
export async function apply(ctx, r, body) {
  busy++;
  try {
    const data = await withApproval(() => post(`/shellmenu/pages/${enc(ctx.page)}/rows/${enc(key(r))}`, body));
    if (data && data.rows) cache.set(ctx.page, { raw: JSON.stringify(data), data });
    return data;
  } catch (e) {
    if (e.code === 'row_gone' || e.code === 'not_found') { e.message = t('errors.row_gone'); ctx.reload(); }
    if (e.code === 'in_game') e.message = t('errors.in_game');
    throw e;
  } finally { busy--; }
}

const key = (r) => (r.id != null ? r.id : r.row);

// Icon per page a submenu row opens (remote page names, shell_menu/remote.inc kRemotePages).
const PAGE_ICONS = {
  console: 'consolecog', information: 'info', hidden_apps: 'eyeoff', power: 'power', fan: 'fan', power_indicator: 'bulb', buzzer: 'volume',
  controller: 'pad', controller_animations: 'sparkles', controller_vibration: 'vibrate', controller_leds: 'dot',
  home: 'house', home_background: 'wallpaper', home_bg_video: 'film', home_bg_image: 'image', home_bg_effects: 'wand', home_particles: 'sparkles',
  clock: 'clock', home_tabs: 'paneltop', home_tab_detail: 'tag', tiles: 'grid', home_profile: 'user',
  system_look: 'palette', global_theme: 'swatch', system_background: 'wallpaper', outlines: 'outline', panels: 'appwindow', icon_color: 'bucket',
  overlays: 'layers', home_osd: 'house', home_osd_settings: 'sliders', performance_osd: 'activity',
  menu_look: 'brush', menu_colors: 'droplet', size_position: 'move', keyboard: 'keyboard', debug: 'bug', settings: 'settings',
};
const pageIcon = (target) => PAGE_ICONS[String(target).split('.')[0]] || 'sliders';
const colourOf = (r) => r.rgb || (typeof r.value === 'string' ? r.value : '#ffffff');
const fmtNum = (r, v) => (r.float ? Number(v).toFixed(r.prec != null ? r.prec : 2) : String(Math.round(v))) + (r.unit || '');

function slider(r, ctx) {
  const min = Number(r.min) || 0, max = Number(r.max) || 100, step = Number(r.step) || 1;
  const out = h('output', { text: r.text || fmtNum(r, r.value) });
  const inp = h('input', { type: 'range', min: String(min), max: String(max), step: String(step), 'aria-label': r.title });
  inp.value = String(r.value);
  const pct = () => inp.style.setProperty('--p', (inp.value - min) / (max - min || 1));
  pct();
  let prev = r.value;
  inp.addEventListener('input', () => { out.textContent = fmtNum(r, inp.value); pct(); });
  // Send on release only: some sliders reload Home or beep per step on the console.
  inp.addEventListener('change', async () => {
    const v = r.float ? Number(inp.value) : Math.round(Number(inp.value));
    el.classList.add('busy');
    try { await apply(ctx, r, { value: v }); prev = v; ctx.refresh(); }
    catch (e) { inp.value = String(prev); out.textContent = prev === r.value && r.text ? r.text : fmtNum(r, prev); pct(); toastErr(e); }
    finally { el.classList.remove('busy'); }
  });
  const el = h('div', { class: 'row stack slide', 'data-id': key(r) },
    h('span', { class: 'tx' }, h('span', { class: 't', text: r.title }), r.sub ? h('span', { class: 's', text: r.sub }) : null),
    h('div', { class: 'end' }, h('div', { class: 'rng' }, inp, out)));
  return el;
}

function buildRow(r, ctx) {
  const base = { t: r.title, s: r.sub || '', ic: ctx.ic && ctx.ic(r), attrs: { 'data-id': key(r) } };
  if (r.console_only && r.type !== 'value' && r.type !== 'submenu') {
    return row({ ...base, cls: 'dis', tap: onPs5, end: h('span', { class: 'pill on-ps5' }, icon('tv'), t('common.on_ps5')) });
  }
  if (r.identity) return row({ ...base, tap: showIdentity, end: icon('chev', 'i chev') });
  if (r.upload) return uploadBlock(r.upload, ctx);
  switch (r.type) {
    case 'position':
      return positionRow(r, ctx, base);
    case 'submenu':
      return row({ ...base, ic: pageIcon(r.target), tap: () => ctx.open(String(r.target), r.title), end: icon('chev', 'i chev') });
    case 'toggle': {
      let el;
      const flip = async (next, sw) => {
        if (next && r.danger === 'reveal' && !(await confirmSheet({ title: t('console.power.confirm', { what: r.title }), ok: t('sm.reveal.ok'), danger: true,
          text: t('sm.reveal.text') }))) return;
        setSwitch(sw, next);
        el.classList.add('busy');
        try { await apply(ctx, r, { value: next }); ctx.refresh(); }
        catch (e) { setSwitch(sw, !next); toastErr(e); }
        finally { el.classList.remove('busy'); }
      };
      const sw = switchEl(!!r.value, flip, r.title);
      el = row({ ...base, tap: () => flip(sw.getAttribute('aria-checked') !== 'true', sw), end: sw });
      return el;
    }
    case 'slider':
      return slider(r, ctx);
    case 'choice': {
      const labels = r.labels || [];
      if (!labels.length) return stepper(r, ctx, base);
      const v = h('span', { class: 'v', text: labels[r.value] != null ? labels[r.value] : r.text || String(r.value) });
      const el = row({ ...base, end: [v, icon('chev', 'i chev')], tap: async () => {
        if (!labels.length) return onPs5();
        const pick = r.preview === 'font' ? await fontSheet(r, labels)
          : r.preview === 'switch' && r.styles ? await switchSheet(r, labels)
            : await chooseSheet({ title: r.title, options: labels.map((label, i) => ({ label, value: i })), value: r.value });
        if (pick === undefined || pick === r.value) return;
        v.textContent = labels[pick];
        el.classList.add('busy');
        try { await apply(ctx, r, { value: pick }); ctx.refresh(); }
        catch (e) { v.textContent = labels[r.value]; toastErr(e); }
        finally { el.classList.remove('busy'); }
      } });
      return el;
    }
    case 'colour':
    case 'color': {
      const rgb = colourOf(r);
      const sw = h('span', { class: 'swatch', style: { background: rgb } });
      const el = row({ ...base, end: [h('span', { class: 'v mono', text: rgb.toUpperCase() }), sw], tap: async () => {
        const hex = await colourSheet(r.title, rgb);
        if (!hex || hex === rgb) return;
        const old = sw.style.background;
        sw.style.background = hex;
        el.classList.add('busy');
        try { await apply(ctx, r, { value: hex }); ctx.refresh(); }
        catch (e) { sw.style.background = old; toastErr(e); }
        finally { el.classList.remove('busy'); }
      } });
      return el;
    }
    case 'action': {
      if (r.input) return textRow(r, ctx, base);
      const el = row({ ...base, cls: r.danger ? 'danger' : '', end: icon('chev', 'i chev'), tap: async () => {
        if (r.danger || r.disconnects) {
          const ok = await confirmSheet({ title: t('console.power.confirm', { what: r.title }), danger: true, ok: r.title,
            text: t('toolbox.runs_now') + (r.disconnects ? ' ' + t('toolbox.disconnects') : '') });
          if (!ok) return;
        }
        el.classList.add('busy');
        try { await apply(ctx, r, { action: true }); toast(r.title, 'ok'); ctx.refresh(); }
        catch (e) { toastErr(e); }
        finally { el.classList.remove('busy'); }
      } });
      return el;
    }
    case 'value':
      return row({ ...base, cls: r.wide ? 'stack' : '', end: h('span', { class: 'v mono', title: String(r.text ?? r.value ?? ''), text: String(r.text ?? r.value ?? '') }) });
    default:
      return null;
  }
}

// Home tab name or icon: the TV asks with its keyboard, the web sends the text.
// Icons are the console's own glyphs: picked from B's grid (ui/glyphpicker.js), sent as the character.
const iconCode = (g) => (g ? g.codePointAt(0).toString(16).toUpperCase() : '');
function textRow(r, ctx, base) {
  const isIcon = r.input === 'icon';
  const shown = isIcon ? iconCode(r.current) : r.current || '';
  let el;
  const send = async (value) => {
    el.classList.add('busy');
    try { await apply(ctx, r, { value }); toast(r.title, 'ok'); ctx.refresh(); }
    catch (e) { toastErr(e); }
    finally { el.classList.remove('busy'); }
  };
  // empty = the tab's default icon again
  const reset = isIcon && shown ? h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('sm.default_icon'), title: t('sm.default_icon'), onclick: () => send('') }, icon('x')) : null;
  const now = shown ? (isIcon ? glyph(shown, 'v') : h('span', { class: 'v', text: shown })) : null;
  el = row({ ...base, end: [now, reset, icon('chev', 'i chev')], tap: async () => {
    if (isIcon) {
      const code = await pickGlyph({ value: shown });
      if (code && code !== shown) send(String.fromCodePoint(parseInt(code, 16)));
      return;
    }
    const next = await promptSheet({ title: r.title, value: shown, max: 40, hint: t('sm.default_name') });
    if (next !== undefined && next !== shown) send(next);
  } });
  return el;
}

// "Show serial number": the same approval as Console > Console details; nothing changes on the TV.
async function showIdentity() {
  let d;
  try { d = await get('/console/identity'); } catch (e) {
    if (e.code !== 'approval_required' && e.code !== 'approval_pending') return toastErr(e);
    if (!(await requestApproval(t('approve.reason.identity')))) return;
    try { d = await get('/console/identity'); } catch (e2) { return toastErr(e2); }
  }
  const kv = (t, v) => (v ? row({ t, s: v }) : null);
  const list = h('div', { class: 'list' }, kv(t('console.id.serial'), d.serial), kv('IDPS', d.idps), kv('OpenPSID', d.open_psid),
    kv(t('console.id.name'), d.system_name), kv(t('console.id.mac'), d.mac));
  for (const s of list.querySelectorAll('.s')) s.classList.add('mono');
  openSheet({ title: t('console.id.title'), text: t('sm.identity.text'), body: list, actions: [{ label: t('common.done'), cls: 'primary' }] });
}

// The menu's place on the screen (the TV moves it with the stick): drag the box, Save sends "x,y".
function positionRow(r, ctx, base) {
  const W = Number(r.width) || 1920, H = Number(r.height) || 1080;
  const text = (x, y) => `${Math.round(x)}, ${Math.round(y)}`;
  const el = row({ ...base, end: [h('span', { class: 'v mono', text: text(r.x, r.y) }), icon('chev', 'i chev')], tap: async () => {
    let x = Number(r.x), y = Number(r.y);
    const menu = h('div', { class: 'smpos-m' });
    const pad = h('div', { class: 'smpos', style: { aspectRatio: `${W} / ${H}` }, role: 'slider', tabindex: '0',
      'aria-label': t('sm.position'), 'aria-valuetext': text(x, y) }, menu);
    const out = h('p', { class: 'hint mono', text: text(x, y) });
    const paint = () => {
      menu.style.left = (x / W) * 100 + '%';
      menu.style.top = (y / H) * 100 + '%';
      menu.style.width = Math.min(100, ((Number(r.menu) || 600) / W) * 100) + '%';
      out.textContent = text(x, y);
      pad.setAttribute('aria-valuetext', text(x, y));
    };
    const at = (e) => {
      const b = pad.getBoundingClientRect();
      x = Math.max(0, Math.min(W, ((e.clientX - b.left) / b.width) * W));
      y = Math.max(0, Math.min(H, ((e.clientY - b.top) / b.height) * H));
      paint();
    };
    pad.addEventListener('pointerdown', (e) => { pad.setPointerCapture(e.pointerId); at(e); });
    pad.addEventListener('pointermove', (e) => { if (pad.hasPointerCapture(e.pointerId)) at(e); });
    pad.addEventListener('keydown', (e) => {
      const d = { ArrowLeft: [-20, 0], ArrowRight: [20, 0], ArrowUp: [0, -20], ArrowDown: [0, 20] }[e.key];
      if (!d) return;
      e.preventDefault();
      x = Math.max(0, Math.min(W, x + d[0]));
      y = Math.max(0, Math.min(H, y + d[1]));
      paint();
    });
    paint();
    const save = await openSheet({
      title: r.title, text: t('sm.position.text'), body: h('div', null, pad, out),
      actions: [{ label: t('common.save'), cls: 'primary', value: true }, { label: t('sm.position.centre'), cls: 'outline', onclick: () => { x = W / 2; y = H / 2; paint(); } },
        { label: t('common.cancel'), cls: 'outline', value: false }],
    });
    if (!save) return;
    el.classList.add('busy');
    try { await apply(ctx, r, { value: `${Math.round(x)},${Math.round(y)}` }); ctx.refresh(); }
    catch (e) { toastErr(e); }
    finally { el.classList.remove('busy'); }
  } });
  return el;
}

// Font choice: each font file drawn in itself, loaded from the console (GET /shellmenu/fonts/{name}).
const faces = new Map(); // file name -> Promise<family|null>
function fontFamily(name) {
  if (!faces.has(name)) {
    const family = 'smf' + faces.size;
    const face = new FontFace(family, `url(/api/v1/shellmenu/fonts/${enc(name)})`);
    faces.set(name, face.load().then((f) => { document.fonts.add(f); return family; }, () => null));
  }
  return faces.get(name);
}
function fontSheet(r, labels) {
  let closeFn;
  const list = h('div', { class: 'list opts', role: 'radiogroup' }, labels.map((label, i) => {
    const sample = h('span', { class: 'smfont', text: t('sm.font.sample') });
    fontFamily(label).then((f) => { if (f) sample.style.fontFamily = `${f}, var(--sans)`; else sample.textContent = t('sm.font.none'); });
    return h('button', { class: 'row tap', type: 'button', role: 'radio', 'aria-checked': String(i === r.value), onclick: () => closeFn(i) },
      h('span', { class: 'tx' }, sample, h('span', { class: 's', text: label })), icon('check', 'i chk'));
  }));
  return openSheet({ title: r.title, text: t('sm.font.text'), body: list, onOpen: (c) => { closeFn = c; } });
}

// Switch styles: the ShellUI sends each style's pieces (styles[i], null = the system's own switch);
// every preview flips on and off by itself with the pieces' own timings.
const argb = (c) => {
  const n = parseInt(String(c).slice(1), 16) >>> 0;
  return `rgba(${(n >>> 16) & 255},${(n >>> 8) & 255},${n & 255},${((n >>> 24) & 255) / 255})`;
};
function switchPreview(st, height = 28) {
  if (!st) { // the system's own: a 64x32 frame with a 26x26 thumb
    const box = h('span', { class: 'smsw sys' }, h('i'));
    return { el: box, set: (on) => box.classList.toggle('on', on) };
  }
  const k = height / st.h;
  const box = h('span', { class: 'smsw', style: { width: st.w * k + 'px', height: height + 'px', overflow: st.clip ? 'hidden' : 'visible' } });
  const parts = st.pieces.map((p) => {
    const el = h('i', { style: { borderStyle: 'solid', borderWidth: p.bw * k + 'px' } });
    box.append(el);
    return { p, el };
  });
  let first = true;
  const put = ({ p, el }, on) => {
    const l = on ? p.on : p.off;
    const ease = `cubic-bezier(${p.curve.join(',')})`;
    const move = `${p.s}s ${ease} ${p.d}s`;
    const col = p.cs >= 0 ? `${p.cs}s linear ${p.cd}s` : move;
    el.style.transition = first || (!on && p.snap) ? 'none'
      : ['left', 'top', 'width', 'height'].map((q) => `${q} ${move}`).concat([`background-color ${col}`, `border-color ${col}`]).join(',');
    Object.assign(el.style, { left: l[0] * k + 'px', top: l[1] * k + 'px', width: l[2] * k + 'px', height: l[3] * k + 'px', background: argb(l[4]), borderColor: argb(l[5]) });
    if (!first && p.path.length && p.ps > 0) el.animate(p.path.map(([at, dx]) => ({ offset: at, transform: `translateX(${dx * k}px)` })), { duration: p.ps * 1000, easing: 'ease-in-out' });
    if (!first && p.dip && on) el.animate([{ opacity: 1 }, { opacity: 0 }, { opacity: 1 }], { duration: p.s * 1000 });
  };
  const set = (on) => { for (const part of parts) put(part, on); first = false; };
  return { el: box, set };
}
function switchSheet(r, labels) {
  let closeFn;
  const previews = [];
  const list = h('div', { class: 'list opts', role: 'radiogroup' }, labels.map((label, i) => {
    const pv = switchPreview(r.styles[i] || null);
    pv.set(false);
    previews.push(pv);
    return h('button', { class: 'row tap', type: 'button', role: 'radio', 'aria-checked': String(i === r.value), onclick: () => closeFn(i) },
      h('span', { class: 'tx' }, h('span', { class: 't', text: label })), h('span', { class: 'end' }, pv.el), icon('check', 'i chk'));
  }));
  let on = false;
  const timer = setInterval(() => {
    if (!list.isConnected && on) return clearInterval(timer);
    on = !on;
    for (const pv of previews) pv.set(on);
  }, 1800);
  return openSheet({ title: r.title, text: t('sm.switch.text'), body: list, onOpen: (c) => { closeFn = c; } })
    .finally(() => clearInterval(timer));
}

// A Shell Menu folder row with "upload": an upload card into that folder, then the page lists the file.
const KINDS = ['video', 'picture', 'avatar', 'icon', 'particle', 'font']; // sm.upload.<kind> (title), upload.saved_in.<kind> (where)
const upTitle = (kind) => t(KINDS.includes(kind) ? 'sm.upload.' + kind : 'sm.upload.file');
async function pickGame() {
  let apps = [];
  try { apps = ((await get('/apps')) || {}).items || []; } catch (e) { toastErr(e); return null; }
  if (!apps.length) return null;
  const id = await chooseSheet({ title: t('sm.icon.game'), text: t('sm.icon.game.text'),
    options: apps.map((a) => ({ label: a.title || a.title_id, sub: a.title_id, value: a.title_id })) });
  return id || null;
}
export function uploadBlock(u, ctx) {
  const exts = (u.exts || []).map((e) => String(e).replace(/^\./, ''));
  const o = {
    key: 'sm-' + u.kind, ic: u.kind === 'font' ? 'file' : 'upload', title: upTitle(u.kind),
    tip: () => t('upload.tip.types', { types: exts.map((e) => e.toUpperCase()).join(', '), size: fmtBytes(u.max) }),
    exts, accept: exts.map((e) => '.' + e).join(','), path: '/shellmenu/media/' + enc(u.kind),
    reason: t('approve.reason.save_files'),
    free: () => null, exists: () => false,
    check: async (file) => {
      if (u.max && file.size > u.max) return t('upload.max', { size: fmtBytes(u.max) });
      if (u.kind !== 'icon') return '';
      const id = await pickGame();
      if (!id) return t('sm.icon.choose');
      o.path = `/shellmenu/media/icon?title=${enc(id)}`;
      return '';
    },
    after: (item) => ctx.reload(item),
  };
  return [bigUploadCard(o), helpNote(t(KINDS.includes(u.kind) ? 'upload.saved_in.' + u.kind : 'upload.saved_in.file', { folder: u.folder }))];
}

// Own look (css/* belongs to the site's theme owner).
document.head.append(h('style', { text: `
.smpos{position:relative;width:100%;border-radius:var(--radius);background:var(--surface-2);box-shadow:inset 0 0 0 1px var(--border);touch-action:none;cursor:crosshair;overflow:hidden}
.smpos:focus-visible{outline:2px solid var(--ring);outline-offset:2px}
.smpos-m{position:absolute;height:46%;transform:translate(-50%,-50%);border-radius:.625rem;background:var(--fg);opacity:.85;pointer-events:none}
.smfont{font-size:1.25rem;line-height:1.3;color:var(--fg);overflow-wrap:anywhere}
.smsw{position:relative;display:inline-block;flex-shrink:0}
.smsw>i{position:absolute;box-sizing:border-box;border-radius:9999px}
.smsw.sys{width:3.5rem;height:1.75rem;border-radius:9999px;background:#3a3a40;transition:background-color .2s}
.smsw.sys>i{left:2px;top:2px;width:1.5rem;height:1.5rem;background:#d8d8dc;transition:transform .2s var(--ease)}
.smsw.sys.on{background:#2f7cf6}.smsw.sys.on>i{transform:translateX(1.75rem);background:#fff}
.smup{display:flex;flex-direction:column;gap:.75rem}` }));

// A choice the console cannot name ahead (no labels): step it with < > like the TV does.
function stepper(r, ctx, base) {
  const n = Number(r.count) || 0, v = h('span', { class: 'v', text: r.text != null ? r.text : String(r.value) });
  let el;
  const step = async (d) => {
    const next = r.value + d;
    if (n && (next < 0 || next >= n)) return;
    el.classList.add('busy');
    try { await apply(ctx, r, { value: next }); ctx.refresh(); } catch (e) { toastErr(e); } finally { el.classList.remove('busy'); }
  };
  const btn = (d, ic, label) => h('button', { class: 'btn outline icon sm', type: 'button', 'aria-label': label, disabled: n ? (d < 0 ? r.value <= 0 : r.value >= n - 1) : false, onclick: () => step(d) }, icon(ic));
  el = row({ ...base, end: [btn(-1, 'back', t('sm.prev')), v, btn(1, 'chev', t('sm.next'))] });
  return el;
}

// A page's rows as the Shell Menu draws them: header rows start a new card, upload folders stand on their own.
function rowsOf(rows, ctx) {
  const out = [];
  let card = null;
  for (const r of rows || []) {
    if (r.type === 'header') { card = null; out.push(sectionLabel(r.title)); continue; }
    const el = buildRow(r, ctx);
    if (!el) continue;
    if (Array.isArray(el)) { card = null; out.push(...el); continue; }
    if (!card) { card = h('div', { class: 'list' }); out.push(card); }
    card.append(el);
  }
  return out;
}

// SSE: every view and row list still on the shown tab fetches its pages again.
const seen = (el) => !!el.closest('.view.on');
let wired = false;
function wire(refetch) {
  views.add(refetch);
  if (wired) return;
  wired = true;
  const all = () => { for (const fn of views) fn(); };
  on('changed', (d) => { if (!d.domain || d.domain === 'shellmenu') all(); });
  on('resync', all);
}
export const loadPages = (pages) => Promise.all(pages.map((p) => getPage(p).catch(() => false)));

// One Shell Menu page view (crumb, title, rows) for a route: show(['console', 'fan']) draws the last page.
// base = the route before the page names (submenus open below it), home = where Back goes from the first page,
// label = the crumb's first name, extra[page]() = more nodes under that page's rows.
export function shellView({ base, home = base, label = t('tab.shellmenu'), extra = {} }) {
  const crumb = h('div'), stage = h('div', { class: 'stage' });
  let route = [], seq = 0, drawn = '';
  const pageId = () => route[route.length - 1] || 'root';
  const back = () => (route.length > 1 ? up() : go(...home));

  function header(title) {
    const names = route.slice(0, -1).map((p) => titles.get(p) || '…');
    clear(crumb,
      route.length ? h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: back, 'aria-label': t('common.back') }, icon('back'), t('common.back')),
        h('span', { class: 'path', text: [label, ...names].join(' / ') })) : null,
      pageHead({ title: title || label }));
  }

  function draw(dir, animate = true) {
    const page = pageId(), c = cache.get(page);
    if (!c) return;
    const d = c.data;
    titles.set(page, d.title);
    header(d.title);
    const ctx = { page, refresh: () => draw(dir, false), reload: () => load('none', true),
      open: (target, title) => { titles.set(target, title); go(...base, ...route, target); } };
    const out = rowsOf(d.rows, ctx);
    if (extra[page]) out.push(...[].concat(extra[page]()));
    const pg = h('div', { class: 'pg' + (animate && dir === 'back' ? ' back' : '') }, out.length ? out : empty('info', t('common.nothing_here'), t('sm.empty')));
    if (!animate) pg.style.animation = 'none';
    clear(stage, pg);
    drawn = page;
  }

  async function load(dir, quiet) {
    const page = pageId(), mine = ++seq, had = cache.has(page);
    if (!had) { header(titles.get(page) || (route.length ? '' : label)); clear(stage, h('div', { class: 'pg' }, skeletonRows(7))); }
    else if (!quiet && !(dir === 'tab' && drawn === page && stage.firstChild)) draw(dir); // tab return: the page is still there
    try {
      const data = await get(`/shellmenu/pages/${enc(page)}`);
      if (mine !== seq || busy) return;
      const raw = JSON.stringify(data);
      if (had && cache.get(page).raw === raw) return;
      cache.set(page, { raw, data });
      draw(dir, !had);
    } catch (e) {
      if (mine !== seq) return;
      if (!had) clear(stage, errorState(e, () => load(dir)));
      else if (!quiet) toastErr(e);
    }
  }

  wire(debounce(() => { if (!busy && seen(stage)) load('none', true); }, 350));
  return { nodes: [crumb, stage], show(r, dir) { route = r; load(dir); } };
}

// Rows of Shell Menu pages in ONE list (the Console tab's sections; pages loaded first with loadPages): submenus open
// at #/<base>/<target>, an upload folder is a row that opens its upload card, ic(r) is the icon of a row that opens no page.
// pick(r, page) filters; after[target] = nodes right after that submenu row; tail = nodes at the end.
export function shellRows(pages, { base, pick = () => true, ic = () => 'sliders', after = {}, tail = [] }) {
  const list = h('div', { class: 'list' });
  const sig = () => pages.map((p) => (cache.get(p) || {}).raw).join('\n');
  let painted = '';
  const paint = () => {
    painted = sig();
    const out = [];
    for (const page of pages) {
      const d = cachedPage(page);
      if (!d) continue;
      const ctx = { page, ic, refresh: paint, reload: () => getPage(page).then(paint, toastErr),
        open: (target, title) => { titles.set(target, title); go(...base, target); } };
      for (const r of d.rows || []) {
        if (r.type === 'header' || !pick(r, page)) continue;
        const el = r.upload ? uploadRow(r.upload, ctx) : buildRow(r, ctx);
        if (el && !Array.isArray(el)) out.push(el);
        if (r.type === 'submenu' && after[r.target]) out.push(...after[r.target]);
      }
    }
    clear(list, ...out, ...tail);
  };
  paint();
  // also while its tab is hidden (cheap, only on changes): a change made in another view shows when it comes back
  const refetch = debounce(() => {
    if (!list.isConnected) { views.delete(refetch); return; }
    if (!busy) loadPages(pages).then(() => { if (sig() !== painted) paint(); });
  }, 350);
  wire(refetch);
  refetch(); // drawn from the cache at once, then checked: the TV may have changed it while another page was open
  return list;
}

function uploadRow(u, ctx) {
  const title = upTitle(u.kind);
  return row({ ic: 'upload', t: title, s: u.folder, end: icon('chev', 'i chev'),
    tap: () => openSheet({ title, body: h('div', { class: 'smup' }, uploadBlock(u, ctx)) }) });
}

const tab = shellView({ base: ['shellmenu'] });

export default {
  id: 'shellmenu', icon: 'menu',
  mount(el) { el.append(...tab.nodes); },
  route(rest, dir) { tab.show(rest, dir); },
};
