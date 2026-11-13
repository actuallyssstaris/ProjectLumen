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
import { glyph, iconUrl } from '../ui/ps5icons.js';
import { platformGlyph } from '../ui/platform.js';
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
export function shellView({ base, home = base, label = t('tab.shellmenu'), extra = {}, onDraw }) {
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
    if (onDraw) onDraw(page);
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

// Preview: the open page as the TV's menu draws it with the current look (shell_menu/apparition_theme.inc,
// menu_view.inc (Akari), anomaly_theme.inc, sweety_panel.inc / sweety_layout.hpp). Sizes are the console's 1080p pixels, shown in
// container units so the menu fits any width. Look rows are found by their ShellUI OptionId (shell_menu/state.inc);
// shortcut: the ids move when that enum changes, fine while the site ships in the same build as the ShellUI.
const LOOK = ['menu_look', 'menu_colors', 'size_position', 'global_theme', 'settings'];
const THEMES = { Akari: akari, Anomaly: anomaly, Apparition: apparition, Kabuki: sweety, 'Modern Aniketos': modern };
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
const hex3 = (hex) => { const n = parseInt(String(hex).slice(1), 16) || 0; return [(n >> 16) & 255, (n >> 8) & 255, n & 255].map((c) => c / 255); };
const mixc = (a, b, k) => a.map((c, i) => c + (b[i] - c) * k);
const css = (c, a = 1) => `rgba(${c.map((x) => Math.round(clamp(x, 0, 1) * 255)).join(',')},${a})`;
function hsv(hue, s, v) { // menu_style.cpp hsv()
  hue = ((hue % 360) + 360) % 360;
  const ch = v * s, p = hue / 60, x = ch * (1 - Math.abs((p % 2) - 1)), m = v - ch;
  const c = [[ch, x, 0], [x, ch, 0], [0, ch, x], [0, x, ch], [x, 0, ch], [ch, 0, x]][Math.min(5, Math.floor(p))];
  return c.map((q) => q + m);
}

function lookOf() {
  const rows = new Map();
  for (const p of LOOK) for (const r of (cachedPage(p) || {}).rows || []) if (r.id != null) rows.set(String(r.id), r);
  const v = (id, d) => (rows.has(id) && rows.get(id).value != null ? rows.get(id).value : d);
  const th = rows.get('4');
  return {
    theme: th && th.labels ? th.labels[th.value] : 'Apparition', light: v('5', 0) === 1,
    anim: clamp(Number(v('177', 3)), 0, 4), speed: clamp(Number(v('178', 100)), 25, 400) / 100,
    opacity: Number(v('179', 0.75)), text: Number(v('172', 18)), weight: [300, 400, 700][v('173', 1)] || 400,
    borderOn: !!v('170', true), border: Number(v('171', 4)), scale: Number(v('169', 1)), width: Number(v('174', 450)),
    left: hex3(v('164', '#ff0a14')), right: hex3(v('165', '#ff0a14')), dual: !!v('175', false), dir: Number(v('176', 0)),
    global: !!v('151', true) && !!v('1', true),
  };
}

// The menu's two colours at a moment (AnimatedColor, GlobalTheme::Color and each look's own palette).
function colours(L, ms) {
  const ph = (ms % 120000) * 0.001 * L.speed;
  const anim = (base, right) => {
    switch (L.anim) {
      case 1: return hsv(ph * 70, 1, 1);
      case 2: return hsv(ph * 70 + (right && !L.global ? 120 : 0), 1, 1);
      case 3: return base.map((c) => c * (0.62 + 0.38 * (Math.sin(ph * 3) * 0.5 + 0.5)));
      case 4: return hsv((right && !L.global ? 238 : 188) + Math.sin(ph * 1.8 + (right && !L.global ? 1.2 : 0)) * 16, 0.9, 1);
      default: return base;
    }
  };
  if (L.theme === 'Akari' && L.global) return L.light ? { l: [0.93, 0.7, 0], r: [0, 0.62, 0.78], dual: true } : { l: [1, 1, 0], r: [0, 1, 1], dual: true };
  if (L.theme === 'Anomaly' && L.global) return { l: [0.95, 0.35, 0.2], r: [0.35, 0.2, 0.95], dual: false };
  if (L.global) { const g = anim(L.left, false); return { l: g, r: g, dual: L.dual }; }
  return { l: anim(L.left, false), r: anim(L.right, true), dual: L.dual };
}

// One absolutely placed box; u() turns console pixels into a share of the menu's width.
function makeU(W) { return (n) => `${((n * 100) / W).toFixed(3)}cqi`; }
function box(u, cls, x, y, w, ht, style, ...kids) {
  return h('div', { class: cls, style: { left: u(x), top: u(y), width: u(w), height: u(ht), ...style } }, ...kids);
}
const txt = (u, cls, x, y, w, ht, text, style) => box(u, 'tx ' + cls, x, y, w, ht, style, h('span', { text }));
const choiceText = (r) => (r.labels && r.labels[r.value] != null ? r.labels[r.value] : r.text != null ? r.text : String(r.value));
// A colour row's hue track with its marker (update_color_slider): the marker at the colour's hue.
function hueTrack(u, x, y, w, ht, rgb) {
  const [r, g, b] = hex3(rgb), mx = Math.max(r, g, b), d = mx - Math.min(r, g, b);
  let hue = !d ? 0 : mx === r ? ((g - b) / d) % 6 : mx === g ? (b - r) / d + 2 : (r - g) / d + 4;
  hue = ((hue * 60) + 360) % 360;
  const at = d < 0.05 && mx > 0.9 ? (1 + 0.92) / 2 : (0.92 * hue) / 360;
  return box(u, 'hue', x, y, w, ht, null, h('i', { style: { left: (at * 100).toFixed(1) + '%', background: rgb } }));
}

// The header's PS5 tag: the console's iconid_tag_ps5 picture, else the site's PS5 glyph.
function ps5Tag() {
  const img = h('img', { src: iconUrl('tag_ps5'), alt: 'PS5', decoding: 'async' });
  img.addEventListener('error', () => img.replaceWith(platformGlyph('ps5')), { once: true });
  return img;
}

// Apparition: grey header and footer bars, gradient separators, a grey bar under the focused row (the default look).
function apparition(L, p) {
  const scale = Math.abs(L.scale - 1) < 0.01 ? 1.5 : clamp(L.scale, 0.6, 1.5);
  const font = Math.max(10, Math.round((L.text * 15) / 18)), row = Math.max(Math.round(18 * scale), font + 4 * scale);
  const W = Math.round(Math.abs(L.width - 450) < 0.01 ? 325 * scale : Math.min(Math.round(clamp(L.width, 300, 900) * clamp(L.scale, 0.6, 1.5)), 900 * scale));
  const inset = 4 * scale, off = Math.max(1, Math.round(scale)), bodyH = Math.max(row, row * p.rows.length), footY = row + bodyH + 2;
  const u = makeU(W), op = L.opacity;
  const banner = L.light ? `rgba(255,255,255,${op})` : `rgba(42,42,42,${op})`;
  const neutral = L.light ? 'rgba(87,89,94,.9)' : 'rgba(255,255,255,.4)';
  const kids = [
    box(u, '', 0, 0, W, row, { background: banner }),
    box(u, '', 0, row, W, bodyH, { background: L.light ? `rgba(214,217,222,${op})` : `rgba(20,20,20,${op})` }),
    box(u, '', 0, footY, W, row, { background: banner }),
    box(u, 'grad', 0, row - 2, W, 2), box(u, 'grad', 0, footY - 2, W, 2),
    box(u, 'hd', 0, off, W, row, { color: 'var(--c50)' }, h('span', { text: 'Aniketos' }), h('span', { class: 'pg', style: { width: u(Math.round(row * (L.light ? 1.5 : 1.22))), height: u(Math.round(row * (L.light ? 1.5 : 1.22))), marginLeft: u(Math.max(4, row * 0.24)) } }, ps5Tag())),
    txt(u, 'c', 0, footY + off, W, row, 'https://goodfeelings.cc', { color: 'var(--c50)' }),
  ];
  if (p.focus >= 0) kids.push(box(u, '', 0, row + p.focus * row, W, row, { background: L.light ? '#fff' : '#2a2a2a' }));
  p.rows.forEach((r, i) => {
    const y = row + i * row, on = i === p.focus, tc = on ? 'var(--c15)' : neutral, vc = on ? 'var(--c85)' : neutral;
    let right = W - inset, val = '';
    if (r.type === 'toggle' || r.type === 'position') {
      const b = 10 * scale, bx = W - 8 * scale - b / 2, by = y + (row - b) / 2, ins = 8 * scale;
      kids.push(box(u, '', bx, by, b, b, { background: L.light ? 'rgb(138,143,153)' : '#2d2d2d' }),
        box(u, '', bx + (b - ins) / 2, by + (b - ins) / 2, ins, ins, { background: r.value === true ? 'var(--r)' : '#000' }));
      right = bx - inset;
    } else if (r.type === 'choice') val = `< ${choiceText(r)}${r.count ? ` [${r.value + 1}/${r.count}]` : ''} >`;
    else if (r.type === 'slider') val = `< ${r.text != null ? r.text : fmtNum(r, r.value)} >`;
    else if (r.type === 'value') val = String(r.text ?? r.value ?? '');
    else if (r.type === 'colour' || r.type === 'color') {
      const tw = Math.round(clamp(right - 8 * scale - W * 0.45, 47 * scale, 73 * scale)), th = Math.max(6, Math.round(row * 0.45));
      const tx = Math.round(right - tw - 4 * scale);
      kids.push(hueTrack(u, tx, Math.round(y + (row - th) / 2), tw, th, colourOf(r)));
      right = tx - Math.round(8 * scale);
    } else if (r.type === 'submenu') kids.push(txt(u, 'c mk', W - inset - row, y + off, row, row, '∴', { color: vc }));
    kids.push(txt(u, '', inset, y + off, Math.max(0, right - 2 * inset), row, r.title, { color: tc }));
    if (val) { const vw = r.wide ? W * 0.8 : W * 0.56; kids.push(txt(u, 'r', W - inset - vw, y + off, vw, row, val, { color: vc })); }
  });
  return { W, H: footY + row, font, kids, rowsY: row, row };
}

const INK = '#1a1c21'; // menu_text_color() on the light menu
// PS3-style controls of Akari and Anomaly (update_ps3_option_control): a square, or a thin track with a knob.
function ps3Control(u, r, y, row, right, trackW, onColour, kids, light) {
  const inset = row * 0.25, dark = light ? 'rgb(128,133,143)' : 'rgb(38,38,38)';
  if (r.type === 'toggle' || r.type === 'position') {
    const b = Math.round(row * 0.7), x = Math.round(right - inset - b);
    kids.push(box(u, '', x, Math.round(y + (row - b) / 2), b, b, { background: r.value === true ? onColour : dark }));
    return x - inset;
  }
  if (r.type !== 'slider') return null;
  const min = Number(r.min) || 0, max = Number(r.max) || 1, k = clamp((Number(r.value) - min) / (max - min || 1), 0, 1);
  const th = Math.max(1, Math.round(row * 0.1)), x = Math.round(right - inset - trackW), kh = Math.round(row * 0.4);
  kids.push(box(u, '', x, Math.round(y + (row - th) / 2), trackW, th, { background: dark }),
    box(u, '', x, Math.round(y + (row - th) / 2), trackW * k, th, { background: onColour }),
    box(u, '', Math.round(x + trackW * k - th / 2), Math.round(y + (row - kh) / 2), th, kh, { background: light ? INK : '#fff' }));
  return x - inset;
}
// Akari and Anomaly rows: title left, value right ("<choice>" on the focused row), controls before it.
function ps3Rows(u, L, p, { x0, W, rowsY, row, trackW, onColour }) {
  const kids = [], pad = row * 0.25, right = x0 + W - pad;
  p.rows.forEach((r, i) => {
    const y = rowsY + i * row, on = i === p.focus;
    let val = '';
    if (r.type === 'submenu') val = '>';
    else if (r.type === 'slider') val = r.text != null ? r.text : fmtNum(r, r.value);
    else if (r.type === 'value') val = String(r.text ?? r.value ?? '');
    else if (r.type === 'choice') {
      const first = r.value <= 0, last = r.count ? r.value + 1 >= r.count : true;
      val = on ? `${first ? ' ' : '< '}${choiceText(r)}${last ? ' ' : ' >'}` : choiceText(r);
    }
    let titleRight = r.type === 'action' ? right : right - W * (r.wide ? 0.8 : 0.43) - pad;
    const ctl = ps3Control(u, r, y, row, x0 + W, trackW, onColour, kids, L.light);
    if (r.type === 'colour' || r.type === 'color') {
      const tw = Math.round(clamp(W * 0.3, 47, 73)), th = Math.max(6, Math.round(row * 0.45)), tx = Math.round(right - tw);
      kids.push(hueTrack(u, tx, Math.round(y + (row - th) / 2), tw, th, colourOf(r)));
      titleRight = tx - 8;
    }
    if (r.type === 'slider' && ctl != null) {
      const vw = Math.max(row * 1.5, val.length * row * 0.45);
      kids.push(txt(u, 'r', ctl - vw, y, vw, row, val));
      titleRight = ctl - vw - pad;
    } else if (ctl != null) titleRight = ctl;
    else if (val) { const vw = W * (r.wide ? 0.8 : 0.43); kids.push(txt(u, 'r', right - vw, y, vw, row, val)); }
    kids.push(txt(u, '', x0 + pad, y, Math.max(0, titleRight - x0 - pad), row, r.title));
  });
  return kids;
}
const ps3Border = (L) => (L.borderOn ? Math.max(1, Math.round(Math.max(1, Math.round(clamp(L.border, 0, 15) * clamp(L.scale, 0.6, 1.5))) * 0.75)) : 0);
const ps3Text = (L) => Math.max(11, Math.round(L.text * clamp(L.scale, 0.6, 1.5)));

// Akari (the PS3's VSH menu): framed header, body and footer with the page's name and [n/N].
function akari(L, p) {
  const S = clamp(L.scale, 0.6, 1.5), width = Math.round(clamp(L.width, 300, 900) * S), b = ps3Border(L), W = width + 2 * b;
  const row = Math.round((ps3Text(L) * 5) / 3), font = Math.round(row * 0.8), bpad = row * 0.5;
  const bodyH = Math.max(row, row * p.rows.length) + bpad * 2, bodyY = b + row + b, footY = bodyY + bodyH + 3 * b;
  const u = makeU(W), bg = `rgba(0,0,0,${L.opacity})`;
  const kids = [
    box(u, '', 0, b, W, row, { background: L.light ? `rgba(255,255,255,${L.opacity})` : bg }),
    box(u, '', b, bodyY, width, bodyH, { background: L.light ? `rgba(214,217,222,${L.opacity})` : bg }),
    box(u, '', b, footY, width, row, { background: L.light ? `rgba(255,255,255,${L.opacity})` : bg }),
  ];
  if (b) {
    for (const [y, ht] of [[bodyY, bodyH], [footY, row]]) kids.push(box(u, '', 0, y, b, ht, { background: 'var(--c0)' }), box(u, '', b + width, y, b, ht, { background: 'var(--c100)' }));
    for (const y of [0, b + row, bodyY + bodyH, footY - b, footY + row]) kids.push(box(u, 'grad', 0, y, W, b));
  }
  if (p.focus >= 0) kids.push(box(u, 'grad hl', b, bodyY + bpad + p.focus * row, width, row));
  const fi = row * 0.125;
  kids.push(txt(u, 'c', 0, b, W, row, 'Aniketos'), txt(u, '', b + fi, footY, width * 0.7 - fi, row, p.title),
    txt(u, 'r', b + width * 0.7, footY, width * 0.3 - fi, row, `[${p.rows.length ? p.focus + 1 : 0}/${p.rows.length}]`),
    ...ps3Rows(u, L, p, { x0: b, W: width, rowsY: bodyY + bpad, row, trackW: width * 0.25, onColour: 'var(--c100)' }));
  return { W, H: footY + row + b, font, kids, rowsY: bodyY + bpad, row };
}

// Anomaly: credit line, framed black header with the page's name, a solid bar on the focused row.
function anomaly(L, p) {
  const S = clamp(L.scale, 0.6, 1.5), width = Math.round(Math.round(clamp(L.width, 300, 900) * S) * 4 / 3), b = ps3Border(L), W = width + 2 * b;
  const row = Math.round((ps3Text(L) * 5) / 3), font = Math.round(row * 0.8), inset = row * 0.25, lh = Math.round(row * 1.1);
  const bodyH = Math.max(row, row * p.rows.length) + inset * 2, frameY = lh + 6, headY = frameY + b, bodyY = headY + lh;
  const u = makeU(W), bg = `rgba(0,0,0,${L.opacity})`;
  // light: one surface under the page name and the rows (the console collapses the header there)
  const kids = L.light ? [box(u, '', b, headY, width, lh + bodyH, { background: `rgba(214,217,222,${L.opacity})` })]
    : [box(u, '', b, headY, width, lh, { background: bg }), box(u, '', b, bodyY, width, bodyH, { background: bg })];
  if (b) kids.push(box(u, 'grad', 0, frameY, W, b), box(u, 'grad', 0, bodyY + bodyH, W, b),
    box(u, '', 0, headY, b, lh + bodyH, { background: 'var(--c0)' }), box(u, '', b + width, headY, b, lh + bodyH, { background: 'var(--c100)' }));
  if (p.focus >= 0) kids.push(box(u, 'grad cur', b, bodyY + inset + p.focus * row, width, row));
  kids.push(txt(u, 'c', 0, 0, W, lh, 'Anomaly - Developed by AlexZero', { fontSize: u(Math.round(lh * 0.8)), color: '#fff' }),
    txt(u, 'c', b, headY, width, lh, p.title, { fontSize: u(Math.round(row * 0.96)), fontWeight: 700 }),
    ...ps3Rows(u, L, p, { x0: b, W: width, rowsY: bodyY + inset, row, trackW: width * 0.25, onColour: L.light ? INK : '#fff' }));
  return { W, H: bodyY + bodyH + b, font, kids, rowsY: bodyY + inset, row };
}

// Kabuki (Sweety in the code): the Kabuki-style panel (shell_menu/sweety_layout.hpp): a rounded card with the page's icon and title, section
// headings, rows of 70 with the console's switch, thin progress lines for numbers and the glass focus on the row.
// The card only: the TV adds a veil and the areas' icon rail, and keeps the card 810 tall.
const SW_ICONS = { root: 'ps5', console: 'ps5', information: 'information', hidden_apps: 'games_and_apps', power: 'power',
  fan: 'performance_advanced', power_indicator: 'power_options', buzzer: 'notification', controller: 'ps5_wireless_controller',
  controller_animations: 'color_correction', controller_vibration: 'immersion', controller_leds: 'game_controller_1', home: 'home',
  home_background: 'image_and_video', home_bg_video: 'image_and_video', home_bg_image: 'photo', home_bg_effects: 'av_transition_effect',
  home_particles: 'celebrate', clock: 'date_time', home_tabs: 'list', home_tab_detail: 'list', tiles: 'grid', home_profile: 'person',
  system_look: 'contrast', global_theme: 'color_correction', system_background: 'photo', outlines: 'av_crop', panels: 'control_center',
  icon_color: 'color_invert', overlays: 'overlay_display', home_osd: 'overlay_display', home_osd_settings: 'overlay_display',
  performance_osd: 'performance_advanced', menu_look: 'customize_menu', menu_colors: 'color_correction',
  size_position: 'av_move_position', keyboard: 'mouse_keyboard', debug: 'build', settings: 'settings' };
const swIcon = (page) => h('img', { src: iconUrl(SW_ICONS[String(page).split('.')[0]] || 'ps5'), alt: '', decoding: 'async' });
// Sweety::Headings: a section starts where the kind of row changes; one odd row stays in the section before it,
// and a page of one section has no headings. Groups: 0 links, 1 settings, 2 actions, 3 readings.
const swGroup = (r) => (r.type === 'submenu' ? 0 : r.type === 'action' ? 2 : r.type === 'value' ? 3 : 1);
function swHeadings(rows) {
  const g = [], head = rows.map(() => -1);
  let n = 0;
  rows.forEach((r, i) => {
    let k = swGroup(r);
    if (i && k !== g[i - 1]) { let e = i; while (e < rows.length && swGroup(rows[e]) === k) e++; if (e - i === 1) k = g[i - 1]; }
    g[i] = k;
    if (!i || k !== g[i - 1]) { head[i] = k; n++; }
  });
  return n < 2 ? rows.map(() => -1) : head;
}
// Sweety::ReadingShare: "45.0%" or "1200 / 8000 MB" is a share; anything else none.
function swShare(text) {
  const m = /^\s*(-?[\d.]+)\s*(?:(%)|\/\s*([\d.]+))?/.exec(String(text ?? ''));
  if (!m || (!m[2] && !m[3])) return -1;
  const rest = String(text).slice(m[0].length).trim();
  if (m[2]) return rest ? -1 : clamp(Number(m[1]) / 100, 0, 1);
  return Number(m[3]) > 0 ? clamp(Number(m[1]) / Number(m[3]), 0, 1) : -1;
}
// Sweety look from Kabuki by stupiditytries (GPL-3.0-or-later, https://github.com/stupiditytries/kabuki-ps5)
function sweety(L, p) {
  const W = Math.round(clamp(L.width * 520 / 450, 420, 760)), pad = 24, rowH = 70, top = 96, u = makeU(W), content = W - 2 * pad;
  const heads = swHeadings(p.rows), tops = [], kids = [];
  let y = top + 8;
  p.rows.forEach((r, i) => {
    if (heads[i] >= 0) {
      if (i) y += 10;
      const words = [t('files.more'), t('memdbg.dk.settings'), t('memdbg.sel.actions'), t('memdbg.dk.status')][heads[i]];
      kids.push(txt(u, 'sw-h', pad, y + 8, content, 30, words));
      y += 46;
    }
    tops.push(y);
    y += rowH;
  });
  const H = Math.min(810, Math.max(300, y + 20));
  kids.unshift(box(u, 'sw-card', 0, 0, W, H), box(u, 'sw-tile', pad, pad, 48, 48, null, swIcon(p.page)),
    txt(u, 'sw-t', 90.5, pad, W - 90.5 - pad, 48, p.title));
  p.rows.forEach((r, i) => {
    const ry = tops[i], on = i === p.focus;
    const share = r.type === 'slider' ? clamp((Number(r.value) - Number(r.min || 0)) / ((Number(r.max) - Number(r.min || 0)) || 1), 0, 1)
      : r.type === 'value' ? swShare(r.text ?? r.value) : -1;
    const colour = r.type === 'colour' || r.type === 'color', line = share >= 0 || colour, live = on && (r.type === 'slider' || colour);
    const ty = ry + (line ? 9 : 16); // the text's 46-tall box: baseline 36 (with a line) or 43 below the row's top
    if (on) kids.push(box(u, 'sw-f', 12, ry + 3, W - 24, rowH - 6));
    let x0 = pad, right = W - pad, val = '';
    if (r.type === 'submenu') {
      kids.push(box(u, 'sw-i', pad, ry + 19, 32, 32, null, swIcon(r.target)), box(u, 'sw-chev', right - 28, ry + 21, 28, 28, null, icon('chev', 'i')));
      x0 = pad + 48; right -= 40;
    } else if (r.type === 'toggle' || r.type === 'position') {
      kids.push(box(u, 'sw-sw' + (r.value === true ? ' on' : ''), right - 64, ry + 19, 64, 32, null, h('i')));
      right -= 80;
    } else if (colour) {
      kids.push(box(u, 'sw-c', right - 26, ty + 6, 26, 26, { background: colourOf(r) }));
      right -= 38;
    } else if (r.type === 'choice') val = choiceText(r);
    else if (r.type === 'slider') val = r.text != null ? r.text : fmtNum(r, r.value);
    else val = String(r.text ?? r.value ?? '');
    const est = (text) => String(text).length * 12; // SST at 23 units, roughly (Kit::TextWidth on the TV)
    const shown = on && r.type === 'choice' ? `‹  ${val}  ›` : val;
    const vw = val ? Math.min(est(shown) + 8, Math.max((r.wide ? 0.7 : 0.45) * content, right - x0 - 24 - est(r.title))) : 0;
    if (val) kids.push(txt(u, 'r sw-v', right - vw, ty, vw, 46, shown));
    kids.push(txt(u, 'sw-r', x0, ty, Math.max(40, right - x0 - (val ? vw + 16 : 0)), 46, r.title));
    if (!line) return;
    const k = colour ? 0.5 : share, hgt = live ? 6 : 4, ly = ry + 54 - (hgt - 4) / 2;
    kids.push(box(u, 'sw-lb', pad, ly, content, hgt), box(u, 'sw-lf' + (live ? ' on' : ''), pad, ly, Math.max(0.1, content * k), hgt));
    if (live) kids.push(box(u, 'sw-th', pad + content * k - 9, ly + hgt / 2 - 9, 18, 18));
  });
  return { W, H, font: 23, kids, sweety: true, rowsY: top, row: rowH, tops };
}

// Modern Aniketos (shell_menu/modern_layout.hpp): a 640 x 1032 card, "ANIKETOS" and the PS5 tag, round area tabs, big rows
// of 88 with a glowing outline, the menu's colour rising from the bottom, five quick tiles and the site's address.
// The TV's Now tab (running game, payload progress) has no data here: the open page is drawn under its area's tab.
const MD_AREAS = ['console', 'controller', 'home', 'system_look', 'overlays', 'keyboard', 'debug', 'menu_look', 'settings'];
const MD_QUICK = ['build', 'application', 'search', 'update', 'game_assists'];
// Skin::Fade's alpha down the card (kit.hpp FadeProfile)
const mdFade = (v) => (v <= 0.46 ? 0 : v <= 0.6 ? (0.32 * (v - 0.46)) / 0.14 : v <= 0.78 ? 0.32 + (0.38 * (v - 0.6)) / 0.18 : 0.7 + (0.25 * (v - 0.78)) / 0.22);
function modern(L, p) {
  const W = 640, H = 1032, P = 22, u = makeU(W), kids = [], top = 200, inset = 18, bottom = 880;
  const img = (name) => h('img', { src: iconUrl(name), alt: '', decoding: 'async' });
  // the outline: the menu's colour on the grey, whiter where the colour under it is strong
  const ring = (y) => (L.light ? 'color-mix(in srgb,var(--r) 85%,#000)' : `color-mix(in srgb,var(--r) ${Math.round(90 * (1 - clamp(mdFade(y / H) * 1.2, 0, 1)))}%,#fff)`);
  kids.push(box(u, 'md-card', 0, 0, W, H), box(u, 'md-fade', 0, 0, W, H),
    h('div', { class: 'hd md-brand', style: { left: 0, top: u(50 - 27), width: u(W), height: u(36), gap: u(6) } },
      h('span', { text: 'ANIKETOS' }), h('span', { class: 'pg', style: { width: u(64), height: u(64), margin: `0 ${u(-2)}` } }, ps5Tag())),
    box(u, 'md-line', P + 24, 70, W - 2 * P - 48, 1.5), box(u, 'md-line', P + 24, 994, W - 2 * P - 48, 1.5),
    txt(u, 'c md-foot', P, 1020 - 19, W - 2 * P, 24, 'https://goodfeelings.cc'));
  const open = MD_AREAS.indexOf(String(p.page).split('.')[0]) + 1, n = MD_AREAS.length + 1, step = (W - 2 * P) / 6;
  const first = clamp(open - 4, 0, n - 6);
  ['quick_menu', ...MD_AREAS.map((a) => SW_ICONS[a])].forEach((name, i) => {
    const slot = i - first;
    if (slot < 0 || slot > 5) return;
    const edge = (slot === 0 && i > 0) || (slot === 5 && i < n - 1);
    kids.push(box(u, 'md-tab' + (i === open ? ' on' : '') + (edge ? ' edge' : ''), P + step * (slot + 0.5) - 20, 62 + 58 - 20, 40, 40, null, img(name)));
  });
  kids.push(txt(u, 'md-title', P, 186 - 22, W - 2 * P, 28, p.title));
  // the rows, a line where Kabuki would start a section; the focused row kept inside the list
  const heads = swHeadings(p.rows), ys = [];
  let y = inset;
  p.rows.forEach((r, i) => { if (i && heads[i] >= 0) y += 18; ys.push(y); y += 96; });
  const view = bottom - top + inset, f = ys[p.focus];
  const shift = f == null ? 0 : Math.max(0, f + 88 + 4 - view);
  const list = [], tops = [];
  p.rows.forEach((r, i) => {
    const ry = ys[i] - shift, on = i === p.focus, fy = top - inset + ry;
    tops.push(ry < 0 || ry + 88 > view ? -1000 : fy);
    if (i && heads[i] >= 0) list.push(box(u, 'md-sep', P + 8, ry - 14, W - 2 * P - 16, 2));
    if (on) list.push(box(u, 'md-f', P, ry, W - 2 * P, 88, { boxShadow: `0 0 0 ${u(4)} ${ring(fy + 44)},0 0 ${u(18)} ${ring(fy + 44)}` }));
    const share = r.type === 'slider' ? clamp((Number(r.value) - Number(r.min || 0)) / ((Number(r.max) - Number(r.min || 0)) || 1), 0, 1)
      : r.type === 'value' ? swShare(r.text ?? r.value) : -1;
    const colour = r.type === 'colour' || r.type === 'color', line = share >= 0 || colour, base = line ? 48 : 54;
    let x0 = P + 24, right = W - P - 24, val = '';
    if (r.type === 'submenu') { list.push(box(u, 'md-i', P + 24, ry + 24, 40, 40, null, swIcon(r.target))); x0 = P + 96; }
    else if (colour) { list.push(box(u, 'sw-c md-sw', P + 24, ry + 24, 40, 40, { background: colourOf(r) })); x0 = P + 96; }
    if (r.type === 'toggle' || r.type === 'position') { list.push(box(u, 'sw-sw' + (r.value === true ? ' on' : ''), right + 4 - 52, ry + 29, 52, 30, null, h('i'))); right -= 52; }
    else if (r.type === 'choice') val = choiceText(r);
    else if (r.type === 'slider') val = r.text != null ? r.text : fmtNum(r, r.value);
    else if (!colour && r.type !== 'submenu' && r.type !== 'action') val = String(r.text ?? r.value ?? '');
    const vw = val ? Math.min(String(on && r.type === 'choice' ? `‹  ${val}  ›` : val).length * 14 + 10, 0.45 * (W - 2 * P)) : 0;
    if (val) list.push(txt(u, 'r md-v', right - vw, ry + base - 30, vw, 40, on && r.type === 'choice' ? `‹  ${val}  ›` : val));
    list.push(txt(u, 'md-r' + (r.type === 'submenu' ? ' pg' : ''), x0, ry + base - 32, Math.max(40, right - x0 - (val ? vw + 16 : 0)), 44, r.title));
    if (!line) return;
    const k = colour ? 0.5 : share, live = on && r.type !== 'value';
    list.push(box(u, 'sw-lb', P + 24, ry + 72, W - 2 * P - 48, 4), box(u, 'sw-lf' + (live ? ' on' : ''), P + 24, ry + 72, Math.max(0.1, (W - 2 * P - 48) * k), 4));
    if (live) list.push(box(u, 'sw-th', P + 24 + (W - 2 * P - 48) * k - 9, ry + 65, 18, 18));
  });
  kids.push(box(u, 'md-list', 0, top - inset, W, view, null, ...list));
  MD_QUICK.forEach((name, i) => kids.push(box(u, 'md-q', P + i * (110 + 11.5), 896, 110, 84, null, img(name))));
  return { W, H, font: 28, kids, sweety: true, tops, row: 88 };
}

function menuPreview() {
  const KEY = 'sm.preview.open', desk = matchMedia('(min-width:900px)'); // desktop: always open, beside the rows (shellmenu.css)
  const stored = () => { try { return localStorage.getItem(KEY) !== '0'; } catch { return true; } };
  const stage = h('div', { class: 'smpv-tv' }), note = h('p', { class: 'smpv-n', text: t('sm.preview.tap') });
  const el = h('details', { class: 'smpv', open: desk.matches || stored() }, h('summary', null, icon('tv'), h('span', { text: t('sm.preview') }), icon('chev', 'i chev')), stage, note);
  el.addEventListener('toggle', () => { if (!desk.matches) try { localStorage.setItem(KEY, el.open ? '1' : '0'); } catch { /* this visit only */ } if (el.open) paint(); });
  desk.addEventListener('change', () => { el.open = desk.matches || stored(); });
  let page = 'root', focus = 0, look = null, frame = 0;
  const pal = (ms) => {
    const c = colours(look, ms), single = look.theme === 'Apparition' ? c.l : c.r;
    const at = (q) => (c.dual ? mixc(c.l, c.r, look.dir === 1 ? 1 - q : q) : single);
    const hl = look.light ? 0.55 : 0.4, cur = (q) => css(look.light ? mixc(at(q), [1, 1, 1], 0.5) : at(q));
    const v = { '--c0': css(at(0)), '--c15': css(at(0.15)), '--c50': css(at(0.5)), '--c85': css(at(0.85)), '--c100': css(at(1)), '--r': css(c.r),
      '--hl0': css(at(0), hl), '--hl1': css(at(1), hl), '--cur0': cur(0), '--cur1': cur(1) };
    for (const [k, x] of Object.entries(v)) stage.style.setProperty(k, x);
  };
  // ~20 fps is plenty for these slow cycles; skipped while another tab is shown
  let last = 0;
  const tick = (ms) => {
    frame = 0;
    if (!el.isConnected || !el.open || !look || !look.anim) return;
    if (ms - last > 50 && seen(el)) { last = ms; pal(ms); }
    frame = requestAnimationFrame(tick);
  };
  function paint() {
    const d = cachedPage(page);
    if (!d || !el.open) return;
    look = lookOf();
    const all = (d.rows || []).filter((r) => r.type !== 'header');
    focus = clamp(focus, 0, Math.max(0, all.length - 1));
    const scroll = Math.max(0, focus - 9), rows = all.slice(scroll, scroll + 10);
    const m = (THEMES[look.theme] || apparition)(look, { title: d.title, rows, focus: all.length ? focus - scroll : -1, page });
    const menu = h('div', { class: 'smpv-m' + (m.sweety ? ' sweety' : '') + (look.light ? ' light' : ''),
      style: { aspectRatio: `${m.W} / ${m.H}`, fontSize: `${((m.font * 100) / m.W).toFixed(3)}cqi`, fontWeight: m.sweety ? '' : look.weight } }, m.kids);
    const u = makeU(m.W); // tap a row: the cursor goes there, as with the D-pad
    rows.forEach((r, i) => menu.append(h('button', { class: 'hit', type: 'button', 'aria-label': r.title, 'aria-pressed': String(i === focus - scroll),
      style: { top: u(m.tops ? m.tops[i] : m.rowsY + i * m.row), height: u(m.row) }, onclick: () => { focus = scroll + i; paint(); } })));
    clear(stage, h('div', { class: 'smpv-w', style: `--mw:${m.W}px;--ar:${(m.W / m.H).toFixed(4)}` }, menu));
    pal(performance.now());
    if (look.anim && !frame) frame = requestAnimationFrame(tick);
  }
  wire(debounce(() => { if (el.isConnected && el.open) loadPages(LOOK).then(paint); }, 350));
  loadPages(LOOK).then(paint);
  return { el, show(p) { if (p !== page) focus = 0; page = p; paint(); } };
}

const preview = menuPreview();
const tab = shellView({ base: ['shellmenu'], onDraw: preview.show });

export default {
  id: 'shellmenu', icon: 'menu',
  mount(el) { el.append(h('div', { class: 'smtab' }, tab.nodes[0], preview.el, tab.nodes[1])); },
  route(rest, dir) { tab.show(rest, dir); },
};
