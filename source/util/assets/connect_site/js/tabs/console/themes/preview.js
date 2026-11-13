/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Themes editor, Screen page (themes contract r2 section 6): the Home drawn in HTML at 1920x1080 and scaled to its box,
// driven by the theme values (Zhi's showVisual/draw/content/panel/startDrag/groupMove/nudge, in our components). Click or
// tap selects an element, dragging moves it (Pointer Events: mouse and touch), the grip resizes it, arrows nudge 1 px
// (Shift 10), Shift-click (or "Move together" on phones) selects several. Boxes measured on the console replace the guesses
// when they belong to the saved file (D34). Layers, a backdrop screenshot and a boxes-only mode as in Zhi's editor.
// Nothing is sent before Save (D22).
import { h, icon, clear, switchEl, setSwitch } from '../../../ui/dom.js';
import { segmented, helpNote } from '../../../ui/kit.js';
import { openSheet } from '../../../ui/sheet.js';
import { toast, toastErr } from '../../../ui/toast.js';
import { t } from '../../../i18n.js';
import { get } from '../../../api.js';
import { assetUrl, isVideo, coverUrl, folderIconUrl, appIconUrl, lsGet, lsSet, markText } from './common.js';
import { ed, values, stockValues, valueOf, setValues, pushUndo, notify, undo, redo, watch, field, loadGames, loadLayout, loadCovers, loadTabs } from './state.js';
import { EL, BY, box, shown, hidden, tileLayout, homeFadeBox, edgeFadeOp, dragKeys, textShadow, magnet, num, rowItems, setGeometry, calibrate, GEO, W, H } from './geometry.js';
import { coverShown } from './layoutdata.js';
import { ELEMENT_FIELDS, RGB_FOLDED } from './pages.js';
import { fieldRow } from './fields.js';
import { drawing, iconValue, TAB_DEFAULT } from './icons.js';
import { LOOK_KEY, backgroundOf, consoleTabs, fontFaces, styleOf, liveRow, homeRow, slotItem, artOf, clockText, henClockText, consoleNow } from './consolelook.js';
import { glyph, normCode, iconUrl } from '../../../ui/ps5icons.js';

// Screen state, kept while the editor is open (selection, mode, layers, the console's measure).
const V = { sel: null, multi: [], mode: 'preview', layers: { folder: false }, measure: null, k: 0.3, group: false, nudge: 1, more: {},
  look: lsGet(LOOK_KEY) === 'approx' ? 'approx' : 'console', live: undefined, focusId: '', avatarTry: 0 }; // live: GET /console/look (null = none)
const BACKDROP = 'ak.themes.backdrop.home';
let backdropMem = null; // a backdrop too big for localStorage stays for this visit

const colour = (v, d) => (/^#[0-9a-f]{6}([0-9a-f]{2})?$/i.test(v || '') ? v : d);
const px = (n) => Math.round(n * 10) / 10 + 'px';
const elLabel = (id) => t('themes.el.' + id);

// The console's measure, used only when it was taken with this theme's saved file (same name and file time).
function measured() {
  const m = V.measure;
  if (!m || !m.measured || !ed.theme || m.theme !== ed.name || Number(m.theme_mtime) !== Number(ed.theme.modified)) return null;
  if (m.tiles && typeof m.tiles.theme === 'string' && m.tiles.theme !== ed.name) return null; // Home drew with another theme (r5)
  return m.boxes || null;
}
export async function readMeasure(manual) {
  try {
    V.measure = await get('/themes/preview');
    useStockGeometry();
    if (manual) toast(measured() ? t('themes.pv.measured.ok') : t('themes.pv.measured.none'), measured() ? 'ok' : '', 4200);
  } catch (e) {
    V.measure = null;
    if (manual) toastErr(e);
    else if (starting(e)) later('measure', () => readMeasure(false));
  }
  notify('soft');
}
// ★ r5: ShellUI starting (503) or the console out of reach for a moment: the preview asks again every few seconds for a
// minute and repaints when the answer comes (r4 notes: one 503 left the Console look empty for good).
const starting = (e) => !!e && (e.status === 503 || e.status === 0 || e.code === 'shellui_unavailable' || e.code === 'shellui_timeout');
const tries = {};
function later(key, fn) {
  tries[key] = (tries[key] || 0) + 1;
  if (tries[key] > 20) return;
  setTimeout(() => { if (!V.page || V.page.isConnected) fn(); }, Math.min(8000, 1500 * tries[key])); // the Screen page left: stop
}
function readLook() {
  get('/console/look').then((l) => { V.live = l; V.liveAt = Date.now(); tries.look = 0; notify('soft'); },
    (e) => { if (starting(e)) later('look', readLook); });
}
function readTabs() {
  loadTabs(true).then((tb) => { if (tb && tb.error && starting(tb.error)) later('tabs', readTabs); notify('soft'); });
}
// The console's own numbers (r5-home): the focus frame's line, Home's stock tile sizes and the row rules calibrated by the
// tiles Home measured with the values it reports beside them (any theme: the values travel with the boxes).
function useStockGeometry() {
  const m = V.measure || {}, tl = m.tiles || {};
  if (m.stock_geometry && typeof m.stock_geometry === 'object') setGeometry(m.stock_geometry);
  if (m.focus_frame && num(m.focus_frame.line_px) > 0) GEO.line = num(m.focus_frame.line_px);
  calibrate(tl.row_values, m.boxes);
}
// What Home reported about itself (GET /themes/preview tiles): only when it drew with the theme being edited, or both stock.
const homeTiles = () => (V.measure && V.measure.tiles) || {};
const homeSame = () => { const tl = homeTiles(); return (tl.theme || '') === (ed.name || '') || (!tl.theme && !ed.name); };
// A text size as the console draws it: every RN size is snapped to the nearest FontSizePS size (tiles.font_sizes).
function snapFont(n) {
  const l = Array.isArray(homeTiles().font_sizes) ? homeTiles().font_sizes.filter((x) => typeof x === 'number' && x > 0) : [];
  if (!(n > 0) || !l.length || !consoleLook()) return n;
  return l.reduce((a, b) => (Math.abs(b - n) < Math.abs(a - n) ? b : a));
}

// --- drawing ---------------------------------------------------------------------------------------------------------

// Pictures and videos by address; a draw keeps only what it used, the rest give their memory back (r3 finding 4). Decoded
// DDS textures stay a minute after their last use (at most DDS_KEEP of them): going back to a tile does not fetch ~8 MB and
// decode it again (r4 review 10).
const wallCache = new Map();
let wallUsed = new Set();
const ddsCache = new Map(); // a DDS texture's address -> {url: a picture made from it, '' while it loads or when it cannot, at: last use}
const DDS_KEEP = 4, DDS_MS = 60000;
function freeUnusedMedia() {
  const now = Date.now(), idle = [...ddsCache].filter(([src]) => !wallUsed.has('dds:' + src)).sort((x, y) => y[1].at - x[1].at);
  idle.forEach(([src, e], i) => {
    if (i < DDS_KEEP && now - e.at < DDS_MS) return;
    ddsCache.delete(src);
    if (e.url) URL.revokeObjectURL(e.url);
  });
  for (const [src, el] of wallCache) {
    if (wallUsed.has(src)) continue;
    wallCache.delete(src);
    if (el.tagName === 'VIDEO') { try { el.pause(); el.removeAttribute('src'); el.load(); } catch { /* already gone */ } }
    else el.removeAttribute('src');
  }
}
function mediaEl(src, video, cls) {
  wallUsed.add(src);
  let el = wallCache.get(src);
  if (!el) {
    el = video ? h('video', { class: cls, src, muted: true, loop: true, autoplay: true, playsInline: true, preload: 'auto' }) : h('img', { class: cls, src, alt: '', decoding: 'async' });
    if (video) { el.muted = el.defaultMuted = true; el.addEventListener('timeupdate', () => { if (!el.isConnected) el.pause(); }); } // a page left behind stops it
    el.addEventListener('error', () => { el.style.display = 'none'; }, { once: true });
    wallCache.set(src, el);
  }
  if (el.tagName === 'VIDEO') setTimeout(() => { try { if (el.isConnected) el.play().catch(() => {}); } catch { /* autoplay refused */ } }, 0);
  return el;
}
// The DDS decoder runs in a Web Worker; without one (an old browser) on the page, as before.
let ddsWorker, ddsSeq = 0;
const ddsWait = new Map();
function decodeOff(url) {
  if (ddsWorker === undefined) {
    try {
      ddsWorker = new Worker(new URL('./ddsworker.js', import.meta.url), { type: 'module' });
      ddsWorker.onmessage = (ev) => { const w = ddsWait.get(ev.data.id); if (w) { ddsWait.delete(ev.data.id); w(ev.data); } };
      ddsWorker.onerror = () => { ddsWorker = null; for (const w of ddsWait.values()) w(null); ddsWait.clear(); };
    } catch { ddsWorker = null; }
  }
  if (!ddsWorker) {
    return Promise.all([import('./dds.js'), fetch(url, { credentials: 'same-origin' }).then((r) => (r.ok ? r.arrayBuffer() : null))])
      .then(([m, buf]) => (buf ? m.decodeDds(buf) : null));
  }
  return new Promise((res) => { const id = ++ddsSeq; ddsWait.set(id, (d) => res(d && !d.error ? d : null)); ddsWorker.postMessage({ id, url }); });
}
// A DDS texture Home draws (its stock texture, a tile's art) as a picture address; '' until decoded or when it is a kind
// this page cannot read (the gradient under it shows then).
function ddsPicture(src) {
  wallUsed.add('dds:' + src);
  let e = ddsCache.get(src);
  if (!e) {
    e = { url: '', at: 0 };
    ddsCache.set(src, e);
    decodeOff(src).then((img) => {
      // not readable now (ShellUI starting, 503): forget it, the next draw after 5 s asks again
      if (!img) { setTimeout(() => { if (ddsCache.get(src) === e && !e.url) ddsCache.delete(src); }, 5000); return null; }
      if (ddsCache.get(src) !== e) return null;
      const cv = document.createElement('canvas');
      cv.width = img.width; cv.height = img.height;
      cv.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(img.data.buffer || img.data), img.width, img.height), 0, 0);
      return new Promise((res) => cv.toBlob(res));
    }).then((blob) => {
      if (!blob || ddsCache.get(src) !== e) return;
      e.url = URL.createObjectURL(blob);
      notify('soft');
    }).catch(() => {});
  }
  e.at = Date.now();
  return e.url;
}
const wallLayer = (name, cls) => mediaEl(assetUrl(ed.name, 'wallpapers', name), isVideo(name), cls);

// --- Console look (★ AniketosHEN): Home from the console's live data --------------------------------------------------

// Home's row as the console drew it (r4: every tile, its real focus), null until a themed Home reported one.
const live = () => liveRow(V.measure);
// On when picked and the console gave its row or its games (no console: the drawing stays the simple one).
const consoleLook = () => V.look === 'console' && V.mode === 'preview' && (!!live() || (Array.isArray(ed.games) && ed.games.length > 0));
const lookClock = () => (V.live && V.live.clock) || {};
// The size Home draws tab names at without a theme size: the stock size when the console reports it, else the one measured
// with no theme or this theme on, never another theme's (r4 review 8).
function stockTabFont() {
  const tl = homeTiles();
  return homeSame() ? num(tl.tab_font) || num(tl.tab_font_stock) : num(tl.tab_font_stock);
}
const fontLoaded = new Set();
// ★ r5: the console's own fonts (GET /system/fonts): its text family SST for all stock text, so the typeface matches the TV,
// and the font that has the tab glyphs. Loaded once per visit; asked again while ShellUI starts.
const SYS = { text: false, glyph: '', glyphFor: '' };
const SST_WEIGHT = { light: '300', roman: '400', regular: '400', medium: '500', bold: '700', heavy: '800' };
function addFace(fam, name, weight) {
  try {
    const ff = new FontFace(fam, `url("/api/v1/system/fonts/${encodeURIComponent(name)}")`, { weight });
    return ff.load().then(() => { document.fonts.add(ff); return true; }, () => false);
  } catch { return Promise.resolve(false); }
}
function loadSysText() {
  if (SYS.textJob || typeof FontFace !== 'function') return;
  SYS.textJob = get('/system/fonts').then((d) => {
    const jobs = [];
    for (const f of (d && d.fonts) || []) {
      const m = /^SST-([A-Za-z]+)\.(otf|ttf)$/.exec(String(f.name || '')), w = m && SST_WEIGHT[m[1].toLowerCase()];
      if (w) jobs.push(addFace('AK SST', f.name, w));
    }
    return Promise.all(jobs).then((ok) => { if (ok.some(Boolean)) { SYS.text = true; notify('soft'); } });
  }, (e) => { SYS.textJob = null; if (starting(e)) later('fonts', loadSysText); });
}
// codes: the tab glyphs Home draws (lowercase hex); the first system font that has them all.
function loadSysGlyphs(codes) {
  const key = codes.join(',');
  if (!key || SYS.glyphFor === key || typeof FontFace !== 'function') return;
  SYS.glyphFor = key;
  get('/system/fonts?has=' + encodeURIComponent(key)).then((d) => {
    const f = ((d && d.fonts) || [])[0];
    const fam = 'AK Glyphs ' + key.replace(/[^0-9a-f]/g, '');
    if (f) addFace(fam, f.name, 'normal').then((ok) => { if (ok && SYS.glyphFor === key) { SYS.glyph = fam; notify('soft'); } });
  }, (e) => { SYS.glyphFor = ''; if (starting(e)) later('glyphs', () => loadSysGlyphs(codes)); });
}
// The theme's font where the console really draws with it (GET /console/look font: the swap is in effect and this theme
// is the active one; r4 review 4). A console without that answer: the theme's font, as before.
function themeFontOn() {
  const f = V.live && V.live.font;
  if (!f || typeof f.custom !== 'boolean') return true;
  return f.custom && !!V.measure && V.measure.active === ed.name;
}
// The theme's font files as one CSS family (FontFace from the theme's assets), '' when the theme sets none.
function themeFont(c) {
  const faces = themeFontOn() ? fontFaces(c) : [];
  if (!faces.length || typeof FontFace !== 'function') return '';
  const fam = 'akzt' + ([...(ed.name + '/' + faces.map((f) => f.file).join('/'))].reduce((a, ch) => (a * 31 + ch.charCodeAt(0)) | 0, 7) >>> 0);
  for (const f of faces) {
    const key = fam + f.weight + f.style;
    if (fontLoaded.has(key)) continue;
    fontLoaded.add(key);
    try {
      const ff = new FontFace(fam, `url("${assetUrl(ed.name, 'fonts', f.file)}")`, { weight: f.weight, style: f.style });
      ff.load().then(() => document.fonts.add(ff), () => {});
    } catch { /* a bad file: the site's font stays */ }
  }
  return `"${fam}", "AK SST", var(--sans)`;
}
// The stock clock as the console writes it (its own 12/24-hour setting, GET /console/look).
const timeNow = () => consoleNow(V.live, V.liveAt);
const clockNow = () => clockText(timeNow(), { twelve: lookClock().twelve_hour === true });
// AniketosHEN's own clock where Home draws its clock (the stock place, or the theme's own-clock box): its text, sizes and
// colours from the console's settings (GET /console/look clock.hen), the date under the time; align = the Text's alignment.
const henClockOn = () => lookClock().hen_clock === true && !!lookClock().hen;
function henClockContent(c, b, align = 'center') {
  const hen = lookClock().hen, { time, date } = henClockText(timeNow(), hen, lookClock().twelve_hour === true);
  // size 0 keeps the clock Text's own size: the theme's clockFontSize, else what Home measured (its box is the time line)
  const tl = homeTiles();
  const sameClock = homeSame() || (tl.themed === false && !num(c.clockFontSize)); // ★ r5: a stock Home's size stands for a theme that keeps it
  const ts = num(hen.ts) ? snapFont(num(hen.ts)) : (sameClock && num(tl.time_font)) || snapFont(num(c.clockFontSize)) || Math.round(b[3] * 0.8);
  const ds = num(tl.date_font) || snapFont(num(hen.ds) || ts * 0.5); // Home's own date size (r4 review 9: ds 17 was drawn too small)
  return h('div', { class: 'ak-fill', style: { flexDirection: 'column', alignItems: { left: 'flex-start', right: 'flex-end' }[align] || 'center', whiteSpace: 'nowrap', textShadow: textShadow(c) || 'none' } },
    h('div', { style: { fontSize: px(ts), lineHeight: px(Math.max(b[3], ts * 1.25)), color: colour(hen.tc, colour(c.clockColor, '#ffffff')) }, text: time }),
    date ? h('div', { style: { fontSize: px(ds), lineHeight: '1.25', marginTop: px(num(hen.gap)), color: colour(hen.dc, '#ffffffd0') }, text: date }) : null);
}
const fstyle = (c, key) => (consoleLook() ? styleOf(c, key) : {});

function tabsContent(c) {
  const homeFont = consoleLook() ? stockTabFont() : 0; // the size Home draws them at
  const fs = snapFont(num(c.tabsFontSize)) || homeFont || 32, col = colour(c.tabsColor, '#ffffff');
  // only the tabs Home really has (Games, Media, our custom tabs); a theme adds none (user request, round 3)
  const list = consoleTabs(ed.tabs && (ed.tabs.work || ed.tabs.base), { games: t('themes.pv.games'), media: t('themes.pv.media') });
  const cl = consoleLook();
  const sel = Math.max(0, list.findIndex((x) => x.id === 'games')); // ★ r5: Home's start tab, not the one the console has open
  // console look: the tab's own glyph in front of its name, as Home draws it
  // console look: the tab's own glyph in front of its name as Home draws it (tiles.glyphs by space id, in the system font
  // that has it); the selected tab bold, the others normal (Home's SST weights)
  const hg = cl ? homeTiles().glyphs || {} : {};
  const codes = Object.values(hg).filter((x) => /^[0-9a-f]{4,5}$/i.test(String(x))).map((x) => String(x).toLowerCase());
  if (cl && codes.length) loadSysGlyphs([...new Set(codes)].sort().slice(0, 16));
  const glyphOf = (tb) => {
    const code = String(hg[tb.space] || '').toLowerCase();
    if (/^[0-9a-f]{4,5}$/.test(code) && SYS.glyph) return h('span', { class: 'ak-tglyph', style: { fontFamily: `"${SYS.glyph}"` }, text: String.fromCodePoint(parseInt(code, 16)) });
    const g = code || tb.glyph;
    return g ? (normCode(g) ? glyph(g, 'ak-tglyph') : g) : null;
  };
  const named = (tb, i) => { const g = cl ? glyphOf(tb) : null; return h('span', { style: { fontWeight: i === sel || (c.tabsSameWeight && !(cl && tb.id === 'custom')) ? '700' : cl ? '400' : '500' } }, // ★ r5: Home's custom tabs keep their own weight
    g ? [g, ' '] : null, tb.name); };
  const items = list.map((tb, i) => {
    let inner;
    if (c.tabsIconsOn) {
      const v = tb.icon ? c[tb.icon] : '';
      if (cl) { // as Home's tabIcons: the theme's icon or the stock one (a custom tab keeps its name without one), tinted
        const hv = v || (tb.icon ? TAB_DEFAULT[tb.icon] : '');
        const tcol = (i === sel && c.tabsPillOn && /^#/.test(c.tabsPillTextColor || '') ? colour(c.tabsPillTextColor, col) : col);
        inner = hv ? homeIcon(hv, Math.max(8, num(c.tabsIconSize) || 48), tcol, tb.icon ? TAB_DEFAULT[tb.icon] : '') : named(tb, i);
      } else inner = iconValue(ed.name, v, num(c.tabsIconSize) || 48, col, tb.icon ? TAB_DEFAULT[tb.icon] : tb.glyph) || named(tb, i);
    } else inner = named(tb, i);
    // ★ r5 console look: Home's own tab box (spaceSwitcherItem padding 8 + marginRight tabsSpacing; with the pill every tab
    // gets the pill's padding, taken back by marginLeft -padX and marginRight spacing - padX, theme_home_js tabElement)
    const sp = c.tabsSpacing === '' || c.tabsSpacing == null ? 64 : num(c.tabsSpacing), pX = Math.max(0, num(c.tabsPillPadX)), pbw = Math.max(0, num(c.tabsPillBorderWidth));
    const st = !cl ? { padding: '8px', marginLeft: i ? px(sp - 16) : '0' }
      : c.tabsPillOn ? { padding: `${px(Math.max(0, num(c.tabsPillPadY)))} ${px(pX)}`, marginLeft: px(-pX), marginRight: px(Math.max(0, sp - pX)), borderRadius: px(num(c.tabsPillCorners)), border: pbw ? `${pbw}px solid transparent` : '0' }
      : { padding: '8px', marginRight: px(sp) };
    st.opacity = i !== sel ? String(c.tabsInactiveOpacity == null ? 0.6 : num(c.tabsInactiveOpacity)) : '1';
    if (i === sel && c.tabsPillOn) {
      const pc = colour(c.tabsPillColor, '#ffffff').slice(0, 7);
      Object.assign(st, { background: pc + Math.round(255 * Math.min(1, c.tabsPillOpacity === '' ? 0.2 : num(c.tabsPillOpacity))).toString(16).padStart(2, '0'),
        borderRadius: px(num(c.tabsPillCorners)), padding: `${px(num(c.tabsPillPadY))} ${px(num(c.tabsPillPadX))}`, color: colour(c.tabsPillTextColor, col),
        border: `${num(c.tabsPillBorderWidth)}px solid ${colour(c.tabsPillBorderColor, 'transparent')}` });
    }
    return h('span', { class: 'ak-tab', style: st }, inner);
  });
  const justify = { center: 'center', right: 'flex-end' }[c.tabsAlign] || 'flex-start';
  let row = h('div', { class: 'ak-tabs', style: { fontSize: px(fs), color: col, textShadow: textShadow(c) || 'none', ...fstyle(c, 'tabsFontStyle') } }, items);
  if (c.tabsGroup) {
    const gsz = num(c.tabsGroupIconSize) || 40, gap = num(c.tabsGroupIconGap);
    const gop = c.tabsGroupIconOpacity === '' || c.tabsGroupIconOpacity == null ? 1 : num(c.tabsGroupIconOpacity);
    const gcol = colour(c.tabsGroupIconColor, '#ffffff');
    const gi = (v, side) => (v ? h('span', { class: 'ak-gi', style: { opacity: String(gop), ['margin' + side]: px(gap) } },
      cl ? homeIcon(String(v), gsz, c.tabsGroupIconColor ? gcol : '') : iconValue(ed.name, String(v).toLowerCase(), gsz, gcol)) : null);
    const bg = c.tabsGroupBgOn && c.tabsGroupBg ? h('span', { class: 'ak-gbg', style: { borderRadius: px(num(c.tabsGroupCorners)), background: colour(c.tabsGroupBg, '#000000').slice(0, 7),
      opacity: String(c.tabsGroupBgOpacity === '' || c.tabsGroupBgOpacity == null ? 1 : num(c.tabsGroupBgOpacity)) } }) : null;
    row = h('div', { class: 'ak-group', style: { height: px(num(c.tabsGroupHeight) || 72), padding: `0 ${px(num(c.tabsGroupPadding))}` } }, bg,
      h('span', { class: 'ak-grow' }, gi(c.tabsGroupLeft || 'l1', 'Right'), row, gi(c.tabsGroupRight || 'r1', 'Left'))); // Home's default keys
  }
  return h('div', { class: 'ak-fill ak-mid', style: { justifyContent: justify } }, row);
}

// ★ An icon value as Home draws it (theme_bar_js icon()): a .png of the theme, else the console's own icon (a key name like
// l1 is controller_key_l1) through GET /system/icons, tinted when the theme gives a colour (IconPS keeps its own look
// otherwise); the editor's drawing while the console cannot answer.
const KEY = { x: 'face_cross', cross: 'face_cross', circle: 'face_circle', square: 'face_square', triangle: 'face_triangle', r1: 'r1', r2: 'r2', r3: 'r3',
  l1: 'l1', l2: 'l2', l3: 'l3', options: 'options', create: 'create', ps: 'ps', touchpad: 'touchpad', up: 'arrow_up', down: 'arrow_down', left: 'arrow_left', right: 'arrow_right' };
function homeIcon(v, size, col, fallback) {
  const k = String(v || '').trim();
  if (!k || /\.(png|jpe?g)$/i.test(k) || k.startsWith('/')) return iconValue(ed.name, k, size, col || '#ffffff', fallback);
  const low = k.toLowerCase(), id = low.startsWith('id:') ? low.slice(3) : KEY[low] ? 'controller_key_' + KEY[low] : low;
  const url = iconUrl(id), st = iconState.get(url);
  if (st === 'bad') return (fallback && drawing(fallback, size, col || '#ffffff')) || iconValue(ed.name, k, size, col || '#ffffff', fallback);
  const box = h('span', { class: 'ak-hicon', style: { width: px(size), height: px(size) } });
  if (st === 'ok') {
    if (col) Object.assign(box.style, { background: col, WebkitMaskImage: `url("${url}")`, maskImage: `url("${url}")` });
    else box.append(h('img', { src: url, alt: '', draggable: false }));
  } else if (!st) { // known once: later draws are made at once (no flicker while dragging)
    iconState.set(url, 'wait');
    const probe = new Image();
    probe.onload = () => { iconState.set(url, 'ok'); notify('soft'); };
    probe.onerror = () => { iconState.set(url, 'bad'); notify('soft'); setTimeout(() => iconState.delete(url), 15000); }; // ShellUI may be starting
    probe.src = url;
  }
  return box;
}
const iconState = new Map(); // a system icon's address -> 'wait' | 'ok' | 'bad'

function barContent(e, c) {
  const sz = (num(c.iconSize) || 38) * (e.id === 'padInfo' ? 1 : num(c[e.id + 'Scale']) || 1);
  const col = e.id === 'padInfo' ? colour(c.padInfoColor, '#ffffff') : '#ffffff';
  const op = String(c[e.id + 'Opacity'] === '' || c[e.id + 'Opacity'] == null ? 1 : num(c[e.id + 'Opacity']));
  const val = c[e.id === 'padInfo' ? 'padInfoIcon' : e.id + 'Icon'], isz = e.id === 'padInfo' ? num(c.padInfoSize) || sz : sz;
  const pic = consoleLook() ? homeIcon(val || { padInfo: 'ps5_wireless_controller', powerBtn: 'power', trophyBtn: 'trophies' }[e.id], isz, col, e.id) : iconValue(ed.name, val, isz, col, e.id);
  const kids = [pic];
  if (e.id === 'padInfo' && c.padInfoBattery !== 'inside') {
    // ★ r5: the battery only as Home shows it (the console's pad state); without it Home leaves the place empty
    const mode = c.padInfoBattery || 'both', bat = padBattery();
    if (!consoleLook()) { // the simple drawing keeps its sample
      if (mode !== 'text') { const b = h('span', { class: 'ak-batt', style: { borderColor: col } }); b.append(h('i', { style: { background: col, width: '80%' } })); kids.push(b); }
      if (mode !== 'icon') kids.push(h('span', { style: { fontSize: px(num(c.padInfoFontSize) || 24), color: col }, text: '80%' }));
    } else if (bat) {
      if (mode !== 'text') kids.push(homeIcon('id:' + batteryIcon(bat), Math.round(isz * 0.8), col));
      if (mode !== 'icon' && bat.pct != null) kids.push(h('span', { style: { fontSize: px(num(c.padInfoFontSize) || 24), color: col }, text: bat.pct + '%' }));
    }
  }
  return h('div', { class: 'ak-fill ak-mid ak-center', style: { gap: '8px', opacity: op } }, kids);
}
// The pad's battery as the console reports it ({pct, charging}), null when it does not.
const padBattery = () => { const p = homeTiles().pad; return p && typeof p === 'object' && (typeof p.pct === 'number' || p.charging) ? p : null; };
const batteryIcon = (b) => (b.pct == null ? (b.charging ? 'battery_charging' : 'battery_unknown') : b.charging ? (b.pct >= 100 ? 'battery_full_charged' : 'battery_charging')
  : b.pct >= 67 ? 'battery_full' : b.pct >= 34 ? 'battery_half' : b.pct >= 10 ? 'battery_low' : 'battery_empty');

function iconContent(e, c) {
  const sz = (num(c.iconSize) || (e.icon === 'profile' ? 44 : 38)) * (num(c[e.icon + 'Scale']) || 1);
  if (e.icon === 'profile') {
    // the console's avatar; a refusal while ShellUI starts is asked again (V.avatarTry) a few times
    const own = c.avatarOn && c.avatar, src = own ? assetUrl(ed.name, 'avatars', c.avatar) : '/api/v1/console/account/avatar' + (V.avatarTry ? '?r=' + V.avatarTry : '');
    const img = h('img', { class: 'ak-avatar', src, alt: '', style: { width: px(sz), height: px(sz) } });
    img.addEventListener('error', () => {
      img.replaceWith(h('span', { class: 'ak-avatar ak-noav', style: { width: px(sz), height: px(sz) } }));
      if (!own && V.avatarTry < 12 && !V.avatarTimer) V.avatarTimer = setTimeout(() => { V.avatarTimer = 0; V.avatarTry++; notify('soft'); }, 5000);
    }, { once: true });
    return h('div', { class: 'ak-fill ak-mid ak-center' }, img);
  }
  const v = c[e.icon + 'Icon'];
  return h('div', { class: 'ak-fill ak-mid ak-center' }, consoleLook() ? homeIcon(v || e.icon, sz, '', e.icon) : iconValue(ed.name, v, sz, '#ffffff', e.icon));
}

// Zhi's ownClockDateFormat tokens (d dd ddd dddd M MM MMM MMMM yy yyyy), in the page's language.
export function clockDate(fmt, d = new Date(), loc) {
  const L = (o) => d.toLocaleDateString(loc, o);
  const map = { dddd: L({ weekday: 'long' }), ddd: L({ weekday: 'short' }), dd: String(d.getDate()).padStart(2, '0'), d: String(d.getDate()),
    MMMM: L({ month: 'long' }), MMM: L({ month: 'short' }), MM: String(d.getMonth() + 1).padStart(2, '0'), M: String(d.getMonth() + 1),
    yyyy: String(d.getFullYear()), yy: String(d.getFullYear()).slice(2) };
  return String(fmt || 'ddd d MMM').replace(/dddd|ddd|dd|d|MMMM|MMM|MM|M|yyyy|yy/g, (m) => map[m]);
}
function ownClockContent(c, b) {
  if (consoleLook() && henClockOn()) return henClockContent(c, b, c.ownClockAlign || 'right'); // Home's clock, at the own-clock place
  const d = consoleLook() ? timeNow() : new Date(), p2 = (n) => String(n).padStart(2, '0');
  const h24 = c.ownClock24h !== false;
  const time = (h24 ? p2(d.getHours()) : (d.getHours() % 12) || 12) + ':' + p2(d.getMinutes()) + (c.ownClockSeconds ? ':' + p2(d.getSeconds()) : '') + (h24 ? '' : d.getHours() < 12 ? ' AM' : ' PM');
  return h('div', { class: 'ak-fill', style: { textAlign: { left: 'left', center: 'center' }[c.ownClockAlign] || 'right', lineHeight: '1.3', textShadow: textShadow(c) || 'none', ...fstyle(c, 'ownClockFontStyle'),
    background: c.aniketos_clockRainbow ? 'linear-gradient(90deg,#ff5f6d,#ffc371,#47e891,#4fb6ff,#c86dd7)' : null, WebkitBackgroundClip: c.aniketos_clockRainbow ? 'text' : null,
    color: c.aniketos_clockRainbow ? 'transparent' : null } },
  h('div', { style: { fontSize: px(num(c.ownClockFontSize) || 31), color: c.aniketos_clockRainbow ? null : colour(c.ownClockColor, '#ffffff') }, text: time }),
  c.ownClockDate ? h('div', { style: { marginTop: px(num(c.ownClockDateGap)), fontSize: px(num(c.ownClockDateFontSize) || 17), color: c.aniketos_clockRainbow ? null : colour(c.ownClockDateColor, '#ffffffb7') },
    text: clockDate(c.ownClockDateFormat, d) }) : null);
}

// The row without the console's report, from the console's games and the Layout data: [{id, name, icon, kind, folder?}] in
// Home's order (the Store is put first by homeRow). At most 64, like Home's report.
function approxRow(c) {
  const games = ed.games || [];
  const L = ed.layout ? ed.layout.work : null;
  const items = rowItems(games, L, 'game', valueOf('foldersPosition'));
  const files = ((ed.covers && ed.covers.files) || []).map((x) => x.name);
  const nameOf = (id) => { const g = games.find((x) => x.id === id); return g ? g.name : id; };
  return { stockBg: '', items: items.slice(0, 64).map((it) => {
    if (it.folder) {
      const f = it.folder;
      const ic = f.icon ? folderIconUrl(f.icon) : L && L.default_icon ? folderIconUrl(L.default_icon) : f.titles[0] ? appIconUrl(f.titles[0]) : '';
      return { id: 'folder:' + f.name, name: f.name, icon: ic, kind: 'folder', folder: f };
    }
    const cov = c.customTilesOn && L ? coverShown(L, files, it.id, '1x1') : null;
    return { id: it.id, name: nameOf(it.id), icon: cov ? coverUrl(cov.file) : appIconUrl(it.id), kind: 'game', bg: '' };
  }) };
}
// The row the preview draws for values c (★ r5): the console's row content (else the approximate one) laid out for the
// edited theme, focused on the tile picked here or on Home's start tile. Never the console's current focus or tab.
function previewRow(c) {
  const lr = consoleLook() ? live() : null;
  return { ...homeRow(lr || approxRow(c), c, V.focusId), live: !!lr };
}

// A row item as the drawing takes it.
const liveItem = (x) => (x ? { id: x.id, name: x.name, icon: x.icon, kind: x.kind, store: x.kind === 'store', folder: x.kind === 'folder', system: x.kind === 'system', fobj: x.folder || null } : null);

function tileEl(b, item, c, focus, rowBox, d) {
  const r = num(c.tileCorners) * (focus ? (num(c.focusSize) || GEO.focus) / (num(c.tileSize) || GEO.tile) : 1);
  // the edge fade as Home works it out: from its own sum of the tile's place, the focus only with tileEdgeFadeFocused
  const fade = focus && !c.tileEdgeFadeFocused ? 1 : edgeFadeOp(c, ...homeFadeBox(c, d || 0));
  const st = { left: px(b[0] - rowBox[0]), top: px(b[1] - rowBox[1]), width: px(b[2]), height: px(b[3]), borderRadius: px(r), opacity: String(fade) };
  const el = h('div', { class: 'ak-tile' + (item && item.store ? ' store' : '') + (item && item.folder ? ' folder' : ''), style: st, 'data-fid': item && !focus ? item.id : null });
  if (item && item.store && !item.icon) {
    const label = h('span', { text: 'PS Store' });
    if (consoleLook()) { // the firmware's own Store picture when it has one
      const img = h('img', { class: 'ak-store', src: '/api/v1/system/icons/ps_store', alt: '', draggable: false });
      img.addEventListener('error', () => img.replaceWith(label), { once: true });
      el.append(img);
    } else el.append(label);
  }
  else if (item && item.icon) {
    const img = h('img', { src: item.icon, alt: '', loading: 'lazy', draggable: false });
    img.addEventListener('error', () => img.remove(), { once: true });
    el.append(img);
  } else if (item && item.kind) el.append(h('span', { class: 'ak-tname', text: item.name })); // a tile Home draws from a texture
  if (item && item.folder && !consoleLook()) el.append(h('span', { class: 'ak-fbadge' }, drawing('folder', Math.round(b[2] * 0.22), '#ffffff')));
  return el;
}

// The focus frame as ShellUI draws it (home_tiles FocusShape): the stock line (GEO.line px at focusThickness 6) scaled by
// focusThickness / 6, around the tile grown by focusGap; the glow only where the theme gives it a colour, and soft.
function frameEl(c, b) {
  if (c.hideFocus) return null;
  const rad = num(c.tileCorners) * (num(c.focusSize) || GEO.focus) / (num(c.tileSize) || GEO.tile);
  const th = num(c.focusThickness) > 0 ? GEO.line * num(c.focusThickness) / 6 : GEO.line;
  const out = Math.max(num(c.focusGap) + GEO.lineOut, -(Math.min(b[2], b[3]) - 2) / 2) + th;
  const rgb = (p) => `rgba(${num(c[p + 'R'])},${num(c[p + 'G'])},${num(c[p + 'B'])},${c[p + 'Alpha'] == null ? 1 : num(c[p + 'Alpha'])})`;
  const line = c.focusLineColorOn ? rgb('focusLine') : c.focusRainbow ? '#ff5f6d' : '#f2f4f8';
  const glow = c.hideGlow || !c.focusGlowColorOn ? 'none' : `0 0 ${px(th * 2)} ${rgb('focusGlow')}`;
  return h('div', { class: 'ak-frame' + (c.focusAnimated !== false && !c.focusLineColorOn ? ' shimmer' : '') + (c.focusRainbow ? ' rainbow' : ''), style: {
    left: px(b[0] - out), top: px(b[1] - out), width: px(b[2] + 2 * out), height: px(b[3] + 2 * out), borderWidth: px(th), borderColor: line,
    borderRadius: px(num(c.focusCorners) || rad + out), boxShadow: glow } });
}

function rowContent(c, rowBox, focusB, row) {
  const slots = tileLayout(c, row.items.length - 1 - row.focus, row.focus);
  const f = slots.find((x) => x.focus), base = f ? f.b : focusB;
  const delta = [focusB[0] - base[0], focusB[1] - base[1]];
  const kids = [];
  for (const s of slots) {
    if (s.focus) continue;
    const b = [s.b[0] + delta[0], s.b[1] + delta[1], s.b[2], s.b[3]];
    if (b[0] > W || b[0] + b[2] < 0) continue;
    const it = slotItem(row, s.d);
    if (it) kids.push(tileEl(b, liveItem(it), c, false, rowBox, s.d));
  }
  return { kids };
}

function nameContent(c, item) {
  const col = colour(c.tileNameColor, '#ffffff');
  // a live tile: the platform badge only on a game, as Home (PS4 titles say PS4)
  const badge = item && item.kind ? (item.kind === 'game' ? (/^CUSA/.test(item.id) ? 'PS4' : 'PS5') : '') : 'PS5';
  // ★ r5 console look: Home's name size (FontSizePS 30, seen on the TV) and its platform badge (a dark box, 2.53 x 1.1 of it)
  const cl = consoleLook(), fs = cl ? (snapFont(30) || 30) * (num(c.tileNameScale) || 1) : 28 * (num(c.tileNameScale) || 1);
  return h('div', { class: 'ak-fill ak-mid', style: { gap: '10px', fontSize: px(fs), color: col, textShadow: textShadow(c) || 'none', whiteSpace: 'nowrap', ...fstyle(c, 'tileNameFontStyle') } },
    c.hidePS5Icon || !badge ? null : h('b', { class: 'ak-ps5', text: badge, style: cl
      ? { width: px(fs * 2.53), height: px(fs * 1.1), boxSizing: 'border-box', display: 'inline-flex', alignItems: 'center', justifyContent: 'center', padding: '0', background: '#000000a0', border: '1px solid #ffffff40', color: col }
      : { background: col } }),
    h('span', { text: (item && item.name) || t('themes.pv.game') }));
}

// The game page's buttons. Console look: as Home draws them, sized from their box (the Play pill as tall as the box, the
// round "..." button beside it; a folder or a system app has no "...").
function hubButtons(c, b, cl, item) {
  const hh = b[3], gap = 16, more = !c.hideMore && !(cl && item && (item.folder || item.system));
  const play = c.hideMediaButtons ? null : h('span', { class: 'ak-play', text: t('themes.pv.play'),
    style: cl ? { width: px(Math.max(hh * 2, b[2] - (more ? hh + gap : 0))), height: px(hh), borderRadius: px(hh / 2), fontSize: px(hh * 0.44) } : null });
  const dots = more ? h('span', { class: 'ak-more', text: '…', style: cl ? { width: px(hh), height: px(hh) } : null }) : null;
  return h('div', { class: 'ak-fill ak-mid', style: { gap: px(gap) } }, play, dots);
}

function folderStripContent(c, b, item) {
  const sz = num(c.foldersStripSize) || 120, gap = c.foldersStripGap === '' ? 16 : num(c.foldersStripGap);
  const L = ed.layout && ed.layout.work, f = L && ((item && item.folder && L.folders.find((x) => x.name === item.name)) || L.folders.find((x) => x.space === 'game'));
  const ids = f ? f.titles : [];
  const n = Math.max(1, Math.round((b[2] + gap) / (sz + gap)));
  const pad = c.foldersStripBgPadding === '' ? 16 : num(c.foldersStripBgPadding);
  const bg = c.foldersStripBgOn === false ? null : h('div', { class: 'ak-sbg', style: { inset: px(-pad), borderRadius: px(c.foldersStripBgCorners === '' ? 24 : num(c.foldersStripBgCorners)),
    background: colour(c.foldersStripBg, colour(c.foldersColor, '#24345a')).slice(0, 7), opacity: String(c.foldersStripBgOpacity === '' ? 0.6 : num(c.foldersStripBgOpacity)) } });
  const ring = colour(c.foldersRingColor, '#ffffff'), rw = c.foldersRingWidth === '' ? 4 : num(c.foldersRingWidth);
  const cells = Array.from({ length: n }, (_, i) => {
    const d = h('div', { class: 'ak-scell', style: { width: px(sz), height: px(sz), borderRadius: px(sz * 0.15), outline: i === 0 ? `${rw}px solid ${ring}` : null } });
    if (ids[i]) d.append(h('img', { src: appIconUrl(ids[i]), alt: '', loading: 'lazy', draggable: false }));
    else d.append(h('span', { text: String(i + 1) }));
    return d;
  });
  return [bg, h('div', { class: 'ak-strip', style: { gap: px(gap) } }, cells)];
}

// The whole screen. Returns the drawn boxes for hit tests and magnets.
function drawScreen(screen) {
  const c = values(), stock = stockValues(), saved = ed.theme ? ed.theme.values : stock, m = measured();
  wallUsed = new Set();
  const kids = [], cl = consoleLook(), row = previewRow(c);
  const focusItem = liveItem(row.items[row.focus]);
  const wall = c.wallpaperOn && typeof c.wallpaper === 'string' && c.wallpaper && !c.wallpaper.startsWith('/') ? c.wallpaper : '';
  const pic = c.aniketos_wallpaperPicture && !String(c.aniketos_wallpaperPicture).startsWith('/') ? c.aniketos_wallpaperPicture : '';
  const backdrop = backdropMem || lsGet(BACKDROP);
  if (cl) { // what Home really shows: the focused tile's art (or the stock texture) under the theme's wallpaper or the user's own file
    const f = row.items[row.focus], focusId = row.live || !f ? '' : f.folder ? f.folder.titles[0] || '' : f.id;
    const layers = backgroundOf(c, { name: ed.name, look: V.live, art: row.live ? artOf(row) : null, focusId });
    kids.push(h('div', { class: 'ak-bg ak-defbg' }));
    for (const l of layers) {
      const url = l.dds ? ddsPicture(l.url) : l.url;
      if (url) kids.push(mediaEl(url, l.kind === 'video', 'ak-bg'));
    }
    // ★ r5: Home lays its hub scrim (a native gradient material) over a tile's art or the stock texture: bright towards the
    // upper right, dark to the left and bottom. Fitted to the TV (11.40: what reaches the screen of the art, by region).
    const top = layers[layers.length - 1];
    if (top && top.kind !== 'video' && (top.from === 'game' || top.from === 'stock'))
      kids.push(h('div', { class: 'ak-fx', style: { background: 'radial-gradient(1000px 500px at 1700px 400px, rgba(0,0,0,.18) 40%, rgba(0,0,0,.68) 100%)' } }));
  } else if (backdrop && (!wall || V.mode === 'boxes')) kids.push(h('img', { class: 'ak-bg', src: backdrop, alt: '' }));
  else {
    if (pic && isVideo(wall)) kids.push(wallLayer(pic, 'ak-bg'));
    if (wall) kids.push(wallLayer(wall, 'ak-bg'));
    else kids.push(h('div', { class: 'ak-bg ak-defbg' }));
  }
  const fx = (o) => kids.push(h('div', { class: 'ak-fx', style: o }));
  if (num(c.bgDim) > 0) fx({ background: '#000', opacity: String(Math.min(1, num(c.bgDim))) });
  if (num(c.aniketos_bgHaze) > 0) fx({ background: '#fff', opacity: String(0.35 * Math.min(1, num(c.aniketos_bgHaze))) });
  if (num(c.bgVignette) > 0) fx({ background: `radial-gradient(ellipse at center, transparent 45%, rgba(0,0,0,${Math.min(1, num(c.bgVignette))}) 100%)` });
  if (num(c.bgEdges) > 0) fx({ background: `linear-gradient(to bottom, rgba(0,0,0,${0.8 * Math.min(1, num(c.bgEdges))}), transparent 22%, transparent 70%, rgba(0,0,0,${0.9 * Math.min(1, num(c.bgEdges))}))` });
  if (c.particlesOn && V.mode === 'preview') {
    const col = colour(c.particlesColor, '#ffffff'), n = Math.min(60, num(c.particlesCount) || 40), size = (num(c.particlesSize) || 6) * (num(c.particlesScale) || 1);
    const dots = h('div', { class: 'ak-fx' });
    for (let i = 0; i < n; i++) dots.append(h('i', { class: 'ak-dot', style: { left: px((i * 9973) % W), top: px((i * 7919) % H), width: px(size), height: px(size), background: col,
      opacity: String(Math.min(1, c.particlesOpacity == null ? 0.7 : num(c.particlesOpacity))) } }));
    kids.push(dots);
  }
  const boxes = {}, drawn = [];
  // a focused folder on the console: Home hides the game page and shows the folder's big title, or its strip when open
  const folderOn = cl && focusItem && focusItem.folder;
  const stripOn = folderOn && c.foldersOpenWithX === false; // ★ r5: a folder the preview focuses is closed, as Home has it
  const layers = folderOn ? { ...V.layers, folder: V.layers.folder || stripOn, folderTitle: !stripOn && c.foldersTitle !== false } : V.layers;
  // ★ r5: a stock Home's measure (Themes off) stands for a theme that leaves the bar where Home has it
  const BAR_KEYS = ['iconsX', 'iconsY', 'clockGap', 'searchX', 'searchY', 'settingsX', 'settingsY', 'profileX', 'profileY', 'hideSearch', 'hideSettings', 'hideProfile', 'searchDetached', 'settingsDetached', 'profileDetached', 'powerBtnOn', 'trophyBtnOn', 'padInfoOn'];
  const stockBox = cl && V.measure && V.measure.measured && homeTiles().themed === false && BAR_KEYS.every((k) => (c[k] || 0) === (stock[k] || 0)) ? V.measure.boxes || null : null;
  for (const e of EL) {
    if (!shown(e, c, layers)) continue;
    const r = !m && stockBox && e.icon && stockBox[e.id] ? box(e, c, stock, stockBox, stock) : box(e, c, stock, m, saved);
    boxes[e.id] = r;
    drawn.push(e.id);
  }
  const shadow = textShadow(c) || 'none';
  for (const id of drawn) {
    const e = BY[id], r = boxes[id], b = r.b;
    const d = h('div', { class: 'ak-el' + (e.group ? ' grp' : '') + (V.sel === id ? ' sel' : '') + (V.multi.includes(id) ? ' multi' : '') + (hidden(e, c) ? ' off' : ''),
      'data-id': id, style: { left: px(b[0]), top: px(b[1]), width: px(b[2]), height: px(b[3]), zIndex: e.group ? '5' : id === 'focus' ? '7' : '8' } });
    if (V.mode === 'preview' && !hidden(e, c)) {
      if (id === 'tabs') d.append(tabsContent(c));
      else if (e.bar) d.append(barContent(e, c));
      else if (e.icon) d.append(iconContent(e, c));
      else if (id === 'clock' && cl && henClockOn()) d.append(henClockContent(c, b));
      else if (id === 'clock') d.append(h('div', { class: 'ak-fill ak-mid', style: { justifyContent: 'flex-end', fontSize: px(snapFont(num(c.clockFontSize)) || 30), color: colour(c.clockColor, '#ffffff'), textShadow: shadow, ...fstyle(c, 'clockFontStyle') },
        text: cl ? clockNow() : '12:34' }));
      else if (id === 'ownClock') d.append(ownClockContent(c, b));
      else if (id === 'tiles') d.append(...rowContent(c, b, boxes.focus ? boxes.focus.b : b, row).kids);
      else if (id === 'focus') { d.append(tileEl([b[0], b[1], b[2], b[3]], focusItem, c, true, b, 0)); }
      else if (id === 'tileName') d.append(nameContent(c, focusItem));
      else if ((id === 'hubTitle' || id === 'hubButtons') && folderOn) { /* Home hides the game page behind a focused folder */ }
      else if (id === 'hubTitle') d.append(h('div', { class: 'ak-fill ak-mid', style: { justifyContent: { center: 'center', right: 'flex-end' }[c.titleAlign] || 'flex-start', fontWeight: '700',
        fontSize: px(num(c.titleFontSize) || 72), color: colour(c.titleColor, '#ffffff'), textShadow: shadow, whiteSpace: 'nowrap', ...fstyle(c, 'titleFontStyle') }, text: (focusItem && focusItem.name) || t('themes.pv.game') }));
      else if (id === 'hubButtons') d.append(hubButtons(c, b, cl, focusItem));
      else if (id === 'folderStrip') d.append(...folderStripContent(c, b, folderOn ? focusItem : null).filter(Boolean));
      else if (id === 'folderTitle') {
        const f = ed.layout && ed.layout.work.folders[0];
        d.append(h('div', { class: 'ak-fill ak-mid', style: { fontSize: px(num(c.folderTitleSize) || 72), color: colour(c.folderTitleColor, '#ffffff'), whiteSpace: 'nowrap', textShadow: shadow },
          text: folderOn ? focusItem.name : f ? f.name : t('themes.pv.folder') }));
      }
    }
    if (id === 'focus' && V.mode === 'preview') { const fr = frameEl(c, [0, 0, b[2], b[3]]); if (fr && !hidden(e, c)) d.append(fr); }
    d.append(h('span', { class: 'ak-tag' + (b[1] < 50 ? ' low' : '') }, elLabel(id) + (r.measured ? '' : ' ≈') + (hidden(e, c) ? ' · ' + t('themes.pv.hidden') : '')));
    if ((e.grow || e.growW) && V.sel === id) d.append(h('span', { class: 'ak-grip', 'data-grip': '1' }));
    kids.push(d);
  }
  // the Aniketos icon of the top bar, where Home measured it (it is not a theme element: nothing to drag)
  const hb = cl && V.live && V.live.hen_icon === true && ((m && m.henIcon) || (stockBox && stockBox.henIcon));
  if (hb) kids.push(h('img', { class: 'ak-henicon', src: '/icons/icon-192.png', alt: '', draggable: false,
    style: { left: px(hb[0] + (hb[2] - Math.min(hb[2], hb[3])) / 2), top: px(hb[1] + (hb[3] - Math.min(hb[2], hb[3])) / 2), width: px(Math.min(hb[2], hb[3])), height: px(Math.min(hb[2], hb[3])) } }));
  // distances from the selected box to the screen edges (Zhi's draw)
  const sb = V.sel && boxes[V.sel] && boxes[V.sel].b;
  if (sb) {
    const cx = sb[0] + sb[2] / 2, cy = sb[1] + sb[3] / 2;
    for (const [dir, a0, a1, at] of [['h', 0, sb[0], cy], ['h', sb[0] + sb[2], W, cy], ['v', 0, sb[1], cx], ['v', sb[1] + sb[3], H, cx]]) {
      const a = Math.max(0, a0), z = Math.min(dir === 'h' ? W : H, a1);
      if (z - a < 24) continue;
      kids.push(h('div', { class: 'ak-dist ' + dir, style: dir === 'h' ? { left: px(a), top: px(at), width: px(z - a) } : { top: px(a), left: px(at), height: px(z - a) } },
        h('span', { text: Math.round(a1 - a0) + ' px' })));
    }
  }
  screen.classList.toggle('boxes', V.mode === 'boxes');
  screen.classList.toggle('console', cl);
  if (cl) loadSysText();
  screen.style.fontFamily = cl ? themeFont(c) || (SYS.text ? '"AK SST", var(--sans)' : '') : '';
  if (cl) Object.assign(screen.style, styleOf(c, '')); else Object.assign(screen.style, { fontWeight: '', fontStyle: '' });
  clear(screen, kids);
  if (cl && c.tabsGroup) fitTabsGroup(screen, boxes, c);
  freeUnusedMedia();
  return { boxes, drawn };
}

// ★ r5: Home's group never runs under the bar buttons on its right (theme_bar_js fitGroup): when it meets one beside it,
// the group is scaled down, kept at its left edge, never below half (R2Test on 11.40: 0.77).
function fitTabsGroup(screen, boxes, c) {
  const g = screen.querySelector('.ak-el[data-id="tabs"] .ak-group');
  if (!g) return;
  const sr = screen.getBoundingClientRect(), k0 = sr.width / W, gr = g.getBoundingClientRect();
  if (!(k0 > 0)) return;
  const x = (gr.left - sr.left) / k0, y = (gr.top - sr.top) / k0, w = g.offsetWidth, gh = g.offsetHeight;
  let right = Infinity;
  for (const id of ['padInfo', 'trophyBtn', 'powerBtn']) {
    const b = boxes[id] && boxes[id].b;
    if (b && b[1] < y + gh && b[1] + b[3] > y && b[0] > x && b[0] < right) right = b[0];
  }
  const pad = c.tabsGroupPadding === '' || c.tabsGroupPadding == null ? 16 : num(c.tabsGroupPadding);
  const k = right === Infinity || !(w > 0) ? 1 : Math.floor(Math.max(0.5, Math.min(1, (right - pad - x) / w)) * 100) / 100;
  if (k < 1) g.style.transform = `translateX(${-Math.round(w * (1 - k) / 2)}px) scale(${k})`;
}

// --- interaction -----------------------------------------------------------------------------------------------------

const selected = () => (V.sel ? [V.sel, ...V.multi.filter((x) => x !== V.sel)] : []);
function select(id, add) {
  if (add && V.sel && id && id !== V.sel) {
    V.multi = V.multi.includes(id) ? V.multi.filter((x) => x !== id) : [...V.multi, id];
  } else { V.sel = id; V.multi = []; }
  notify('select');
}
// the position fields of the selected elements, each once (a part of a selected parent moves with it)
function groupFields(c) {
  const sel = selected(), out = [], seen = new Set();
  for (const id of sel) {
    const e = BY[id];
    if (!e || (e.parent && sel.includes(e.parent))) continue;
    const k = dragKeys(e, c);
    for (const [axis, key] of [['x', k.mx], ['y', k.my]]) if (key && !seen.has(key) && field(key) && field(key).supported) { seen.add(key); out.push({ axis, key, start: num(c[key]) }); }
  }
  return out;
}
function nudge(dx, dy) {
  const c = values();
  const fs = groupFields(c);
  if (!fs.length) return;
  setValues(Object.fromEntries(fs.map((f) => [f.key, Math.round(f.start + (f.axis === 'x' ? dx : dy))])));
}
function toggleHide() {
  const e = BY[V.sel];
  const k = e && (e.hide || e.on);
  if (k && field(k) && field(k).supported) setValues({ [k]: !valueOf(k) });
}

function startDrag(ev, id, grip, layout, tile) {
  const e = BY[id];
  if (!e) return;
  const c = values(), sx = ev.clientX, sy = ev.clientY;
  const groupMove = !grip && V.multi.length && selected().includes(id);
  if (!groupMove && V.sel !== id) select(id, false);
  const keys = dragKeys(e, c);
  const fs = groupMove ? groupFields(c) : grip ? [] : [['x', keys.mx], ['y', keys.my]].filter(([, k]) => k && field(k) && field(k).supported)
    .map(([axis, key]) => ({ axis, key, start: num(c[key]) }));
  const growKey = grip ? (e.growW || e.grow) : '';
  if (grip && !(field(growKey) && field(growKey).supported)) return;
  if (!fs.length && !grip) { if (tile && V.mode === 'preview') { V.focusId = tile; notify('soft'); } return; }
  const b0 = layout.boxes[id] && layout.boxes[id].b;
  const targets = { x: [0, W / 2, W], y: [0, H / 2, H] };
  for (const o of layout.drawn) {
    if (o === id || BY[o].parent === id || e.parent === o || !layout.boxes[o]) continue;
    const tb = layout.boxes[o].b;
    targets.x.push(tb[0], tb[0] + tb[2] / 2, tb[0] + tb[2]);
    targets.y.push(tb[1], tb[1] + tb[3] / 2, tb[1] + tb[3]);
  }
  const startGrow = grip ? num(c[growKey]) : 0;
  let moved = false;
  const target = ev.currentTarget;
  try { target.setPointerCapture(ev.pointerId); } catch { /* capture is a nicety */ }
  const move = (m) => {
    let dx = (m.clientX - sx) / V.k, dy = (m.clientY - sy) / V.k;
    if (!moved && Math.abs(dx) + Math.abs(dy) < 3 / V.k) return;
    if (!moved) { moved = true; pushUndo(); }
    V.guides = [];
    if (!grip && b0 && !m.shiftKey && !groupMove) {
      const gx = keys.mx ? magnet(b0[0] + dx, b0[2], targets.x, 8 / V.k) : null, gy = keys.my ? magnet(b0[1] + dy, b0[3], targets.y, 8 / V.k) : null;
      if (gx) { dx += gx.d; V.guides.push(['x', gx.at]); }
      if (gy) { dy += gy.d; V.guides.push(['y', gy.at]); }
    }
    if (grip) setValues({ [growKey]: Math.max(e.growW ? 20 : 40, Math.round(startGrow + (e.growW ? dx : Math.max(dx, dy)))) }, { undo: false, soft: true });
    else setValues(Object.fromEntries(fs.map((f) => [f.key, Math.round(f.start + (f.axis === 'x' ? dx : dy))])), { undo: false, soft: true });
  };
  const up = () => {
    target.removeEventListener('pointermove', move);
    target.removeEventListener('pointerup', up);
    target.removeEventListener('pointercancel', up);
    V.guides = [];
    if (moved) notify();
    else if (tile && V.mode === 'preview') { V.focusId = tile; notify('soft'); } // ★ a click on a tile focuses it, as on the console
  };
  target.addEventListener('pointermove', move);
  target.addEventListener('pointerup', up);
  target.addEventListener('pointercancel', up);
}

// --- side panel ------------------------------------------------------------------------------------------------------

const supported = (k) => { const f = field(k); return f && f.supported && !f.personal && !RGB_FOLDED.test(k); };
function elementKeys(id, c) {
  const e = BY[id], spec = ELEMENT_FIELDS[id] || { basic: [], more: [] };
  const k = dragKeys(e, c);
  const own = [e.on, k.mx, k.my, e.grow, e.growW].filter(Boolean);
  const uniq = (l) => [...new Set(l)].filter(supported);
  const basic = uniq([...own, ...spec.basic]);
  return { basic, more: uniq(spec.more).filter((x) => !basic.includes(x)) };
}

function panel(layout) {
  const c = values();
  if (!V.sel || !layout.boxes[V.sel]) {
    const groups = [['top', ['tabs', 'search', 'settings', 'profile', 'powerBtn', 'trophyBtn', 'padInfo', 'clock', 'ownClock']],
      ['row', ['tiles', 'focus', 'tileName', 'folderStrip', 'folderTitle']], ['hub', ['hubTitle', 'hubButtons']]];
    return h('div', { class: 'zt-vp' }, h('h3', { class: 'zt-vph', text: t('themes.pv.elements') }), h('p', { class: 'muted zt-vpt', text: t('themes.pv.elements.tip') }),
      groups.map(([g, ids]) => h('div', { class: 'zt-vpg' }, h('p', { class: 'hdr', text: t('themes.pv.group.' + g) }),
        h('div', { class: 'zt-elbtns' }, ids.map((id) => h('button', { class: 'chip zt-elbtn' + (layout.boxes[id] && !hidden(BY[id], c) ? '' : ' dim'), type: 'button',
          onclick: () => { if (!layout.boxes[id] && BY[id].layer) V.layers[BY[id].layer] = true; select(id, false); } }, elLabel(id)))))),
      h('div', { class: 'zt-keys2 muted' }, t('themes.pv.keys')));
  }
  const id = V.sel, e = BY[id], r = layout.boxes[id];
  const { basic, more } = elementKeys(id, c);
  const head = h('div', { class: 'zt-vph2' },
    h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.pv.all'), title: t('themes.pv.all'), onclick: () => select(null) }, icon('back')),
    h('h3', { class: 'zt-vph', text: elLabel(id) }),
    h('span', { class: 'badge' + (r.measured ? ' solid' : ''), title: r.measured ? t('themes.pv.chip.measured.tip') : t('themes.pv.chip.estimated.tip'),
      text: r.measured ? t('themes.pv.chip.measured') : t('themes.pv.chip.estimated') }));
  const pos = h('p', { class: 'mono muted zt-vpt', text: `x ${Math.round(r.b[0])}, y ${Math.round(r.b[1])}, ${Math.round(r.b[2])}×${Math.round(r.b[3])}` });
  const hideKey = e.hide || (e.parent && BY[e.parent].hide);
  // "Hide this element": the element's hide field (hideTabs, hideClock...), labelled for what it does here
  let hideRow = null;
  if (hideKey && supported(hideKey)) {
    const sw = switchEl(!!c[hideKey], (next, b) => { setSwitch(b, next); setValues({ [hideKey]: next }); }, t('themes.pv.hide_el'));
    hideRow = h('div', { class: 'list' }, h('div', { class: 'row tap', onclick: (ev) => { if (!sw.contains(ev.target)) sw.click(); } },
      h('span', { class: 'ic' }, icon('eyeoff')), h('span', { class: 'tx' }, h('span', { class: 't', text: t('themes.pv.hide_el') }), h('span', { class: 's mono', text: hideKey })), h('span', { class: 'end' }, sw)));
  }
  const align = id === 'focus' ? h('div', { class: 'zt-align' }, h('span', { class: 'muted', text: t('themes.pv.align') }),
    [['top', 0], ['middle', 0.5], ['bottom', 1]].map(([k, f]) => h('button', { class: 'btn outline sm', type: 'button',
      onclick: () => setValues({ focusY: Math.round((num(c.tileSize) - num(c.focusSize)) * f) }) }, t('themes.pv.align.' + k)))) : null;
  const list = (keys) => (keys.length ? h('div', { class: 'list' }, keys.filter((k) => k !== hideKey).map((k) => fieldRow(field(k), { compact: true }))) : null);
  const det = more.length ? h('details', { class: 'zt-more', open: V.more[id] || null, ontoggle: (ev) => { V.more[id] = ev.target.open; } },
    h('summary', null, icon('chev'), t('themes.pv.more', { n: more.length })), list(more)) : null;
  const resetKeys = [...basic, ...more];
  const reset = h('button', { class: 'btn outline sm', type: 'button', onclick: () => setValues(Object.fromEntries(resetKeys.filter((k) => ed.pending.has(k) || (ed.theme.set || []).includes(k)).map((k) => [k, null]))) },
    icon('restart'), t('themes.pv.reset'));
  return h('div', { class: 'zt-vp' }, head, pos, hideRow, align, list(basic), det, h('div', { class: 'zt-vpacts' }, reset));
}

// --- the page ----------------------------------------------------------------------------------------------------------

function layersSheet() {
  const c = values();
  const rows = [['folder', null, t('themes.pv.layer.folder')], ['ownClock', 'ownClock'], ['powerBtn', 'powerBtnOn'], ['trophyBtn', 'trophyBtnOn'], ['padInfo', 'padInfoOn'],
    ['searchDetached', 'searchDetached'], ['settingsDetached', 'settingsDetached'], ['profileDetached', 'profileDetached'], ['tabsGroup', 'tabsGroup'], ['tabsIconsOn', 'tabsIconsOn']]
    .filter(([, k]) => !k || supported(k));
  const body = h('div', { class: 'list' }, rows.map(([id, key, label]) => {
    const on = key ? !!c[key] : !!V.layers[id];
    const sw = switchEl(on, (next, b) => {
      setSwitch(b, next);
      if (key) { setValues({ [key]: next }); if (next && BY[id]) select(id, false); }
      else { V.layers[id] = next; if (next) select('folderStrip', false); else notify('select'); }
    }, label || t('themes.f.' + key));
    return h('div', { class: 'row tap', onclick: (ev) => { if (ev.target !== sw && !sw.contains(ev.target)) sw.click(); } },
      h('span', { class: 'tx' }, h('span', { class: 't', text: label || t('themes.f.' + key) })), h('span', { class: 'end' }, sw));
  }));
  return openSheet({ title: t('themes.pv.layers'), text: t('themes.pv.layers.text'), body });
}

function backdropPick() {
  const input = h('input', { type: 'file', accept: 'image/*', class: 'sr' });
  input.addEventListener('change', () => {
    const f = input.files[0];
    if (!f) return;
    const rd = new FileReader();
    rd.onload = () => {
      backdropMem = null;
      if (!lsSet(BACKDROP, rd.result) || lsGet(BACKDROP) !== rd.result) { backdropMem = rd.result; toast(t('themes.pv.backdrop.session'), '', 4200); }
      V.mode = 'boxes';
      notify('select');
    };
    rd.readAsDataURL(f);
  });
  document.body.append(input);
  input.click();
  setTimeout(() => input.remove(), 60000);
}

export function screenPage() {
  const stage = h('div', { class: 'ak-stage', tabindex: '0', role: 'application', 'aria-label': t('themes.pv.stage') });
  const screen = h('div', { class: 'ak-screen' });
  stage.append(screen);
  const side = h('div', { class: 'zt-vside' });
  const chip = h('span', { class: 'badge' });
  const undoB = h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.ed.undo'), title: t('themes.ed.undo') + ' (Ctrl+Z)', onclick: () => undo() }, icon('back'));
  const redoB = h('button', { class: 'btn ghost icon sm zt-flip', type: 'button', 'aria-label': t('themes.ed.redo'), title: t('themes.ed.redo') + ' (Ctrl+Shift+Z)', onclick: () => redo() }, icon('back'));
  const mode = segmented({ items: [{ id: 'preview', label: t('themes.pv.mode.preview') }, { id: 'boxes', label: t('themes.pv.mode.boxes') }], value: V.mode, label: t('themes.pv.mode'),
    onChange: (id) => { V.mode = id; notify('select'); } });
  const look = segmented({ items: [{ id: 'console', label: markText(t('themes.pv.look.console'), true) }, { id: 'approx', label: t('themes.pv.look.approx') }], value: V.look, label: t('themes.pv.look'),
    onChange: (id) => { V.look = id; lsSet(LOOK_KEY, id); notify('select'); } });
  const lookNote = h('p', { class: 'muted zt-vnote', text: t('themes.pv.look.nodata') });
  const groupB = h('button', { class: 'btn outline sm zt-grpbtn', type: 'button', 'aria-pressed': String(V.group), onclick: () => { V.group = !V.group; groupB.setAttribute('aria-pressed', String(V.group)); } },
    icon('move'), t('themes.pv.group'));
  const clearB = h('button', { class: 'btn ghost sm', type: 'button', onclick: () => { lsSet(BACKDROP, null); backdropMem = null; notify('select'); } }, t('themes.pv.backdrop.clear'));
  const bar = h('div', { class: 'zt-vbar' }, undoB, redoB, mode, look,
    h('button', { class: 'btn outline sm', type: 'button', onclick: layersSheet }, icon('layers'), t('themes.pv.layers')),
    h('button', { class: 'btn outline sm', type: 'button', onclick: backdropPick }, icon('image'), t('themes.pv.backdrop')),
    clearB,
    h('button', { class: 'btn outline sm', type: 'button', onclick: () => readMeasure(true) }, icon('refresh'), t('themes.pv.measure')), groupB, chip);
  const pad = h('div', { class: 'zt-npad', 'aria-label': t('themes.pv.nudge') },
    [['up', 0, -1, 'arrowdown', 'r180'], ['left', -1, 0, 'back', ''], ['right', 1, 0, 'back', 'r180'], ['down', 0, 1, 'arrowdown', '']].map(([n, dx, dy, ic, cls]) =>
      h('button', { class: 'btn tonal icon zt-n-' + n + ' ' + cls, type: 'button', 'aria-label': t('themes.pv.nudge.' + n), onclick: () => nudge(dx * V.nudge, dy * V.nudge) }, icon(ic))),
    h('button', { class: 'btn outline sm zt-n-step', type: 'button', onclick: (ev) => { V.nudge = V.nudge === 1 ? 10 : 1; ev.currentTarget.textContent = V.nudge + ' px'; } }, V.nudge + ' px'));
  const page = h('div', { class: 'zt-screen' }, h('div', { class: 'zt-vmain' }, bar, lookNote, stage, pad, helpNote(t('themes.pv.help'))), side);
  let layout = { boxes: {}, drawn: [] };

  const fit = () => { V.k = stage.clientWidth / W || V.k; screen.style.transform = `scale(${V.k})`; };
  new ResizeObserver(fit).observe(stage);
  const paint = (kind) => {
    if (!ed.theme || !ed.cat) return;
    layout = drawScreen(screen);
    for (const [ax, at] of V.guides || []) screen.append(h('div', { class: 'ak-guide ' + ax, style: ax === 'x' ? { left: px(at) } : { top: px(at) } }));
    const m = measured();
    chip.textContent = m ? t('themes.pv.chip.measured') : t('themes.pv.chip.estimated');
    chip.className = 'badge' + (m ? ' solid' : '');
    chip.title = m ? t('themes.pv.chip.measured.tip') : t('themes.pv.chip.estimated.tip');
    undoB.disabled = !ed.undo.length; redoB.disabled = !ed.redo.length;
    clearB.hidden = !(backdropMem || lsGet(BACKDROP));
    mode.set(V.mode);
    look.set(V.look);
    look.hidden = V.mode === 'boxes';
    lookNote.hidden = !(V.look === 'console' && V.mode === 'preview' && V.gamesTried && !consoleLook());
    if (kind !== 'soft' || !side.firstChild) {
      const sy = side.scrollTop;
      clear(side, panel(layout));
      side.scrollTop = sy;
    }
    fit();
  };
  watch(page, paint);

  stage.addEventListener('pointerdown', (ev) => {
    if (ev.button > 0) return;
    const el = ev.target.closest('.ak-el');
    if (!el) { select(null); return; }
    let id = el.dataset.id;
    const grip = !!ev.target.closest('[data-grip]');
    // the smallest box under the pointer wins over the row (Zhi's multiClick rule)
    const r = screen.getBoundingClientRect(), x = (ev.clientX - r.left) / V.k, y = (ev.clientY - r.top) / V.k;
    let area = 1e12;
    for (const o of grip ? [] : layout.drawn) {
      const b = layout.boxes[o].b;
      if (x < b[0] || y < b[1] || x > b[0] + b[2] || y > b[1] + b[3]) continue;
      if (b[2] * b[3] < area) { area = b[2] * b[3]; id = o; }
    }
    stage.focus({ preventScroll: true });
    if (ev.shiftKey || ev.ctrlKey || ev.metaKey || V.group) { ev.preventDefault(); select(id, true); return; }
    ev.preventDefault();
    const tile = ev.target.closest('[data-fid]');
    startDrag(ev, id, grip && id === V.sel, layout, tile ? tile.dataset.fid : '');
  });
  stage.addEventListener('keydown', (ev) => {
    if (!V.sel) return;
    const s = ev.shiftKey ? 10 : 1;
    const dir = { ArrowLeft: [-s, 0], ArrowRight: [s, 0], ArrowUp: [0, -s], ArrowDown: [0, s] }[ev.key];
    if (dir) { ev.preventDefault(); nudge(dir[0], dir[1]); }
    else if (ev.key === 'Escape') select(null);
    else if (ev.key === 'h' || ev.key === 'H') toggleHide();
  });

  Promise.all([loadGames().catch(() => null), loadLayout().catch(() => null), loadCovers().catch(() => null), loadTabs().catch(() => null)]).then(() => {
    V.gamesTried = true;
    if (ed.tabs && ed.tabs.error && starting(ed.tabs.error)) later('tabs', readTabs);
    notify('soft');
  });
  V.page = page;
  for (const k of Object.keys(tries)) tries[k] = 0;
  if (!V.measure) readMeasure(false);
  if (!V.live) { V.live = null; readLook(); }
  requestAnimationFrame(() => paint(''));
  return page;
}

// Ctrl+Z / Ctrl+Shift+Z anywhere in the editor (not while typing).
export function undoKeys(ev) {
  if (!(ev.ctrlKey || ev.metaKey) || ev.key.toLowerCase() !== 'z') return;
  if (ev.target.closest && ev.target.closest('input,textarea,[contenteditable]')) return;
  ev.preventDefault();
  if (ev.shiftKey) redo(); else undo();
}
