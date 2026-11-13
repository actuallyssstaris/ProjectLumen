// Themes editor, Screen page: the pure parts of the "Console look" mode (AniketosHEN's own addition, not from ZhiThemes).
// The preview draws Home from the console's live data: what Home really shows behind everything, the tabs that really
// exist, the theme's fonts. Nothing per firmware: every answer comes from the theme values and the console's API.
// Pure (no DOM): the Node tests load it as it is.

export const LOOK_KEY = 'ak.themes.look';

const num = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : 0);
const local = (v) => typeof v === 'string' && v !== '' && !v.startsWith('/'); // a file of the theme (a path = the user's own media)
const isVid = (f) => /\.(mp4|m4v)$/i.test(f);
const assetPath = (name, file) => `/api/v1/themes/${encodeURIComponent(name)}/assets/wallpapers/${encodeURIComponent(file)}`;
const lookMedia = (look) => {
  const b = look && look.background;
  return b && (b.kind === 'video' || b.kind === 'picture') && b.url ? { kind: b.kind, url: b.url, from: 'look' } : null;
};

// A picture Home reported (a tile's icon or art, its stock texture), through the read-only route that serves only those.
export const fileUrl = (p) => (typeof p === 'string' && p.startsWith('/') ? '/api/v1/themes/preview/file?path=' + encodeURIComponent(p) : '');
const isDds = (p) => /\.dds(\.zst)?$/i.test(p || ''); // 13.42 keeps its textures zstd-packed; the route unpacks them

// Home's row as the console reported it (GET /themes/preview `tiles`): {items: [{id, name, kind, icon (url), bg (console
// path)}], stockBg (console path)}, or null without a report. Only its content is used: the focus, the open folder and the
// tab are the edited preview's own (★ r5: not a live mirror). The Games row; a report's `all` list (the row before any
// theme hid tiles) wins when there.
export function liveRow(m) {
  const t = m && m.tiles, sp = t && t.spaces, r = sp && typeof sp === 'object' ? sp.game : null;
  const list = r && (Array.isArray(r.all) && r.all.length ? r.all : r.items);
  if (!Array.isArray(list) || !list.length) return null;
  const items = list.map((x) => ({ id: String(x.id || ''), name: String(x.name || x.id || ''), kind: String(x.kind || 'game'), icon: fileUrl(x.icon),
    bg: typeof x.bg === 'string' ? x.bg : '' }));
  return { items, stockBg: String(t.stock_bg || '') };
}

const STORE = 'NPXS40047';
// The row Home draws for the edited values c (theme_home_js removedIds/rowLimit): the tiles the theme hides taken out, the
// games cut to rowMaxGames (system and web tiles stay), the Store first unless hidden (a report made under a theme that hid
// it lacks it). focusId = the tile picked in the preview; else Home's start focus, the first tile after the Store.
// -> {items, focus (index), stockBg}.
export function homeRow(row, c, focusId = '') {
  const hide = new Set(String(c.hideTiles || '').split(',').map((x) => x.trim()).filter(Boolean));
  if (c.hideStore === true) hide.add(STORE);
  if (c.hideAllApps === true) hide.add('NPXS40056');
  if (c.hideGallery === true) hide.add('NPXS40075');
  let items = ((row && row.items) || []).filter((x) => x.kind === 'web' || !hide.has(x.id));
  if (!hide.has(STORE) && !items.some((x) => x.id === STORE)) items.unshift({ id: STORE, name: 'PlayStation Store', kind: 'store', icon: '', bg: '' });
  const max = Math.floor(num(c.rowMaxGames));
  if (max >= 1 && max < 12) { let kept = 0; items = items.filter((x) => !(x.kind === 'game' || x.kind === 'app') || ++kept <= max); }
  let focus = focusId ? items.findIndex((x) => x.id === focusId) : -1;
  if (focus < 0) focus = items.length > 1 && items[0].kind === 'store' ? 1 : 0;
  return { items, focus, stockBg: (row && row.stockBg) || '' };
}

// The item in the tile d places from the focus (tileLayout's d), null past the ends.
export const slotItem = (row, d) => row.items[row.focus + d] || null;

// What Home shows under the theme for the focused tile: its art, else the firmware's stock texture, else nothing.
export function artOf(row) {
  const it = row && row.items[row.focus], path = (it && it.bg) || (row && row.stockBg) || '';
  return path ? { kind: 'picture', url: fileUrl(path), dds: isDds(path), from: it && it.bg ? 'game' : 'stock' } : null;
}

// The layers behind Home, back to front ([{kind: 'picture'|'video', url, from, dds?}]), as ShellUI maps a theme (look_map.cpp
// ApplyTheme): the focused tile's art always at the bottom (a theme wallpaper the console cannot load leaves it showing);
// with wallpaperOn the theme's video plays over its picture, or its picture stands alone; a wallpaper that is the user's own
// file (a path, the Aniketos theme) is what Home's look shows now (GET /console/look).
// ctx = {name: the theme, look: GET /console/look or null, art: artOf(live row) or null, focusId: the focused title or ''}.
export function backgroundOf(c, ctx) {
  const under = ctx.art ? [ctx.art] : ctx.focusId ? [{ kind: 'picture', url: `/api/v1/apps/${encodeURIComponent(ctx.focusId)}/background`, from: 'game' }] : [];
  return [...under, ...themeLayers(c, ctx)];
}
function themeLayers(c, ctx) {
  if (c.wallpaperOn === true) {
    const wall = local(c.wallpaper) ? c.wallpaper : '', pic = local(c.aniketos_wallpaperPicture) ? c.aniketos_wallpaperPicture : '';
    const video = wall && isVid(wall) ? wall : '', picture = pic || (video ? '' : wall);
    const out = [];
    if (picture) out.push({ kind: 'picture', url: assetPath(ctx.name, picture), from: 'theme' });
    if (video) out.push({ kind: 'video', url: assetPath(ctx.name, video), from: 'theme' });
    if (out.length) return out;
    const own = (c.wallpaper && !local(c.wallpaper)) || (c.aniketos_wallpaperPicture && !local(c.aniketos_wallpaperPicture));
    const m = own ? lookMedia(ctx.look) : null;
    if (m) return [m];
  }
  return [];
}

// The tabs Home really has (GET /themes/layout/tabs). A theme adds none. tw.bar is the one source when there (the bar as
// Home drew it, r3 review 5); without it: Games and Media unless hidden, then our custom tabs that are shown.
// -> [{id: games|media|custom, space, slot, name, glyph (the tab's own glyph), icon (the theme field)}]; names = fallbacks.
export function consoleTabs(tw, names) {
  if (tw && Array.isArray(tw.bar) && tw.bar.length) {
    return tw.bar.map((x) => {
      const custom = x.kind === 'custom', id = custom ? 'custom' : x.id === 'media' ? 'media' : 'games';
      return { id, space: String(x.id || ''), slot: x.slot, name: x.name || names[id] || '', glyph: x.icon || '',
        icon: custom ? 'aniketos_tabsCustom' + (num(x.slot) + 1) + 'Icon' : id === 'games' ? 'tabsGameIcon' : 'tabsMediaIcon' };
    });
  }
  const out = [];
  for (const id of ['games', 'media']) {
    const s = tw && (tw.stock || []).find((x) => x.id === id);
    if (s && s.visible === false) continue;
    out.push({ id, space: id === 'games' ? 'game' : 'media', name: (s && s.name) || names[id], glyph: (s && s.icon) || '', icon: id === 'games' ? 'tabsGameIcon' : 'tabsMediaIcon' });
  }
  // r3-tabs: a custom tab's icon is the theme field of its slot; without one the console keeps its name
  for (const x of (tw && tw.tabs) || []) if (x.visible !== false && x.name) out.push({ id: 'custom', slot: x.slot, name: x.name, glyph: x.icon || '', icon: 'aniketos_tabsCustom' + (x.slot + 1) + 'Icon' });
  return out;
}

// The theme's font files as @font-face entries ([{file, weight, style}]): systemFont and its bold/italic siblings. A missing
// sibling uses the regular file when systemFontMissing is 'same' (the console does the same), else the browser's font.
export function fontFaces(c) {
  const reg = local(c.systemFont) ? c.systemFont : '';
  if (!reg) return [];
  const same = c.systemFontMissing !== 'system';
  const out = [{ file: reg, weight: '400', style: 'normal' }];
  for (const [key, weight, style] of [['systemFontBold', '700', 'normal'], ['systemFontItalic', '400', 'italic'], ['systemFontBoldItalic', '700', 'italic']]) {
    const f = local(c[key]) ? c[key] : same ? reg : '';
    if (f) out.push({ file: f, weight, style });
  }
  return out;
}

// A font style choice ('', bold, italic, bold italic, element font) as CSS; the element's own choice, else the theme's.
export function styleOf(c, key) {
  const v = String((key && c[key]) || c.fontStyle || '');
  return { fontWeight: /bold/.test(v) ? '700' : null, fontStyle: /italic/.test(v) ? 'italic' : null };
}

// AniketosHEN's own clock as Home writes it (home_inject_js.inc clockTime / clockDate) from its settings hen (GET /console/look
// clock.hen): {time, date}; date '' when off. hour 1 = 24 h with two digits, 2 = 12 h with hen.am/pm, 0 = the system's form.
export function henClockText(d, hen, twelve = false) {
  const p2 = (n) => String(n).padStart(2, '0'), hr = d.getHours(), ss = hen.seconds ? ':' + p2(d.getSeconds()) : '';
  const time = hen.hour === 1 ? p2(hr) + ':' + p2(d.getMinutes()) + ss
    : hen.hour === 2 ? ((hr % 12) || 12) + ':' + p2(d.getMinutes()) + ss + ' ' + (hr < 12 ? hen.am || 'AM' : hen.pm || 'PM')
      : clockText(d, { twelve, seconds: !!hen.seconds });
  if (!hen.date) return { time, date: '' };
  const day = p2(d.getDate()), month = Array.isArray(hen.months) && hen.months[d.getMonth()] ? hen.months[d.getMonth()] : p2(d.getMonth() + 1);
  const year = hen.year ? String(d.getFullYear()) : '';
  const parts = hen.order === 2 ? [month, day, year] : hen.order === 3 ? [year, month, day] : [day, month, year];
  let date = parts.filter(Boolean).join(typeof hen.sep === 'string' ? hen.sep : ' ');
  if (Array.isArray(hen.weekdays) && hen.weekdays[d.getDay()]) date = hen.weekdays[d.getDay()] + ', ' + date;
  return { time, date };
}

// The console's wall clock now (GET /console/look time: its epoch when fetched and its zone), as a Date whose local fields
// read as the console's; the page's own clock without it. fetchedAt = Date.now() when the look came.
export function consoleNow(look, fetchedAt, now = Date.now()) {
  const tm = look && look.time;
  if (!tm || typeof tm.epoch !== 'number' || !fetchedAt) return new Date(now);
  let ms = tm.epoch * 1000 + (now - fetchedAt);
  if (typeof tm.offset === 'number') ms += (tm.offset + new Date(ms).getTimezoneOffset()) * 60000;
  return new Date(ms);
}

// The clock as the console writes it: twelve = the console's 12-hour setting (GET /console/look clock.twelve_hour), lead = two
// hour digits (the HEN's own clock), seconds when asked. AM/PM as the system clock writes it in English.
export function clockText(d, { twelve = false, lead = false, seconds = false } = {}) {
  const p2 = (n) => String(n).padStart(2, '0');
  let hr = d.getHours();
  if (twelve) hr = hr % 12 || 12;
  return (lead ? p2(hr) : String(hr)) + ':' + p2(d.getMinutes()) + (seconds ? ':' + p2(d.getSeconds()) : '') + (twelve ? (d.getHours() < 12 ? ' AM' : ' PM') : '');
}
