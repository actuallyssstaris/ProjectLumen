/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Themes preview geometry (themes contract r2, 6.2): where each Home element sits on the 1920x1080 screen for a set of theme
// values. Ported from Zhi's editor (EL, box, tileLayout, barIconsInBar, barBtnW, edgeFadeOp), only for the fields AniketosHEN
// applies. Two sources: Zhi's stock guesses (measured on a stock Home) moved by the values, or a box the console measured
// with the theme's saved values, moved by (working value - saved value). Pure (no DOM): the Node tests load it as it is.

export const W = 1920, H = 1080;
export const num = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : 0);
const on = (c, k) => c[k] === true;

// Zhi's EL, cut to our element ids (the Home theme script reports the same ids, except "focus", the focused tile inside
// "tiles", which the editor works out from the row). dx/dy = [field, factor]; mx/my = the fields a drag moves.
export const EL = [
  { id: 'tabs', guess: [84, 0, 611, 126], dx: [['tabsX', 1]], dy: [['tabsY', 1]], mx: 'tabsX', my: 'tabsY', hide: 'hideTabs' },
  { id: 'powerBtn', bar: true, on: 'powerBtnOn', mx: 'powerBtnX', my: 'powerBtnY' },
  { id: 'trophyBtn', bar: true, on: 'trophyBtnOn', mx: 'trophyBtnX', my: 'trophyBtnY' },
  { id: 'padInfo', bar: true, on: 'padInfoOn', mx: 'padInfoX', my: 'padInfoY' },
  { id: 'search', icon: 'search', guess: [1232, 35, 104, 56], dx: [['iconsX', 1], ['clockGap', -1], ['searchX', 1]], dy: [['iconsY', 1], ['searchY', 1]],
    mx: 'searchX', my: 'searchY', hide: 'hideSearch', free: 'searchDetached' },
  { id: 'settings', icon: 'settings', guess: [1440, 35, 104, 56], dx: [['iconsX', 1], ['clockGap', -1], ['settingsX', 1]], dy: [['iconsY', 1], ['settingsY', 1]],
    mx: 'settingsX', my: 'settingsY', hide: 'hideSettings', free: 'settingsDetached' },
  { id: 'profile', icon: 'profile', guess: [1544, 35, 104, 56], dx: [['iconsX', 1], ['clockGap', -1], ['profileX', 1]], dy: [['iconsY', 1], ['profileY', 1]],
    mx: 'profileX', my: 'profileY', hide: 'hideProfile', free: 'profileDetached' },
  { id: 'clock', guess: [1736, 38, 100, 50], dx: [['iconsX', 1], ['clockX', 1]], dy: [['iconsY', 1], ['clockY', 1]], mx: 'clockX', my: 'clockY', hide: 'hideClock' },
  { id: 'ownClock', on: 'ownClock', mx: 'ownClockX', my: 'ownClockY', growW: 'ownClockWidth' }, // hideClock hides only the stock clock (Home)
  // measureY: Home's row box (its wrapper or strand) tells the row's top and height; its left edge is not a tile's, so x stays
  { id: 'tiles', group: true, measureY: true, mx: 'rowX', my: 'rowOffsetY', hide: 'hideTiles' },
  { id: 'focus', parent: 'tiles', mx: 'focusX', my: 'focusY', grow: 'focusSize', hide: 'hideTiles' },
  { id: 'tileName', guess: [357, 248, 400, 34], dx: [['tileNameX', 1], ['focusSize', 1], ['rowX', 1]], dy: [['tileNameY', 1], ['rowOffsetY', 1], ['tileSize', 0.5], ['focusSize', 0.5]],
    mx: 'tileNameX', my: 'tileNameY', hide: 'hideTileName' },
  { id: 'folderStrip', layer: 'folder', mx: 'foldersStripX', my: 'foldersStripY', grow: 'foldersStripSize' },
  { id: 'folderTitle', layer: 'folder', mx: 'folderTitleX', my: 'folderTitleY' },
  { id: 'hubTitle', guess: [172, 689, 772, 76], dx: [['titleX', 1]], dy: [['titleY', 1], ['rowOffsetY', 1], ['focusSize', 1]], mx: 'titleX', my: 'titleY', hide: 'hideTitle' },
  { id: 'hubButtons', guess: [172, 845, 422, 73], dx: [['buttonsX', 1]], dy: [['buttonsY', 1], ['rowOffsetY', 1], ['focusSize', 1]], mx: 'buttonsX', my: 'buttonsY', hide: 'hideButtons' },
];
export const BY = Object.fromEntries(EL.map((e) => [e.id, e]));
// The fields that move an element (for the measured-box correction and the undo of a drag).
export const moveKeys = (e, c) => (e.free && on(c, e.free) ? [e.free + 'X', e.free + 'Y'] : [e.mx, e.my]).filter(Boolean);
// The drag fields of an element now (a detached icon moves by its own X/Y).
export function dragKeys(e, c) {
  if (e.free && on(c, e.free)) return { mx: e.free + 'X', my: e.free + 'Y' };
  return { mx: e.mx, my: e.my };
}

// ★ The row as Home's own Strand lays it out (home-ui components/Strand + useStrandAnimation, the same in every firmware's
// bundle): tile i sits at i*(R+u) in a strand starting at strandStyle.marginLeft + paddingLeft, scrolled so the focus is at
// slot 0; each tile gets transform [scale s, translateY R/2, translateX off] (the translate is scaled), with s = A = F/R
// and off = u/2 for the focus, s = 1 and off = R/(2A) + u*A after it, -R/(2A) before it. The theme adds focusX/Y before the
// scale (unscaled) and rowGapAfter/Before to off (focusGaps); rowX moves the strand; rowTileGap is u. All tiles are
// top-aligned at the row's top. The numbers in GEO are the stock Home's (module 23 / the Strand styles); setGeometry()
// takes the console's own when it reports them (r5-home stock geometry).
// line/lineOut: the stock focus frame's line in px at focusThickness 6 and how far outside the tile it starts (seen on the TV).
// cal: what the console's measured tiles differ from these rules by (calibrate()), per slot kind: f focus, a after, b before.
export const GEO = { left: 172, pad: 25, rowY: 126, tile: 106, focus: 168, gap: 8, line: 4.5, lineOut: 1, cal: { f: 0, a: 0, b: 0, y: 0 } };
export function setGeometry(g) {
  for (const k of Object.keys(GEO)) if (g && typeof g[k] === 'number' && Number.isFinite(g[k])) GEO[k] = g[k];
}
// ★ r5: calibrate the rules by Home's own measure (GET /themes/preview: boxes tileFocus/tileNext/tilePrev measured with the
// values tiles.row_values). The difference between the measure and the rule for those same values is the console's own
// offset, the same for every theme; a box missing (off screen, not measured) or far off (caught mid-animation) leaves
// that part at 0. stock_tile/stock_focus are Home's own sizes before any theme.
export function calibrate(rv, boxes) {
  const cal = { f: 0, a: 0, b: 0, y: 0 };
  if (!rv || typeof rv !== 'object') { GEO.cal = cal; return cal; }
  if (num(rv.stock_tile) > 0) GEO.tile = num(rv.stock_tile);
  if (num(rv.stock_focus) > 0) GEO.focus = num(rv.stock_focus);
  const ok = (b) => Array.isArray(b) && b.length === 4 && b.every((x) => typeof x === 'number' && Number.isFinite(x)) && b[2] > 0; // 0,0,0,0 = not on screen
  const near = (d) => (Math.abs(d) <= 120 ? Math.round(d * 10) / 10 : 0);
  const B = boxes || {}, plain = rv;
  GEO.cal = { f: 0, a: 0, b: 0, y: 0 };
  if (ok(B.tileFocus)) cal.f = near(B.tileFocus[0] - slotX(plain, 0)[0]);
  if (ok(B.tileNext)) { cal.a = near(B.tileNext[0] - slotX(plain, 1)[0]); cal.y = near(B.tileNext[1] - rowTop(plain)); }
  else if (ok(B.tileFocus)) cal.y = near(B.tileFocus[1] - num(rv.focusY) - rowTop(plain));
  if (ok(B.tilePrev)) cal.b = near(B.tilePrev[0] - slotX(plain, -1)[0]);
  GEO.cal = cal;
  return cal;
}
// u: Home takes rowTileGap only inside -100..400 (tileGap()), else the stock gap.
export const tileGap = (c) => { const g = c.rowTileGap; return typeof g === 'number' && g >= -100 && g <= 400 ? g : GEO.gap; };
// [left, width] of the tile d places from the focus (d = 0 the focus), as Home draws it at rest.
export function slotX(c, d) {
  const R = num(c.tileSize) || GEO.tile, F = num(c.focusSize) || GEO.focus, A = F / R, u = tileGap(c);
  const o = GEO.left + GEO.pad + num(c.rowX), P = R + u;
  // focusGaps only runs when a gap is set and the after-offset lies past the focus one (theme_home_js)
  const gaps = (num(c.rowGapAfter) || num(c.rowGapBefore)) && R / A / 2 + u * A > u / 2;
  const k = GEO.cal || {};
  if (d === 0) return [o + R / 2 + u * A / 2 - F / 2 + num(c.focusX) + num(k.f), F];
  if (d > 0) return [o + d * P + R / (2 * A) + u * A + (gaps ? num(c.rowGapAfter) : 0) + num(k.a), R];
  return [o + d * P - R / (2 * A) - (gaps ? num(c.rowGapBefore) : 0) + num(k.b), R];
}
export const rowTop = (c) => GEO.rowY + num(c.rowOffsetY) + num((GEO.cal || {}).y);

// The tiles of the row for values c: [{b:[x,y,w,h], d, focus}] for d = -before..after (d = places from the focus). Slots
// wholly off screen are left out.
export function tileLayout(c, after = 12, before = 1) {
  const y = rowTop(c), out = [];
  for (let d = -Math.max(0, before); d <= Math.max(0, after); d++) {
    const [x, w] = slotX(c, d);
    if (x > W || x + w < 0) continue;
    out.push({ b: [Math.round(x), d === 0 ? y + num(c.focusY) : y, w, w], d, focus: d === 0 });
  }
  return out;
}
// Home's edge fade takes each tile's place from its own sum (theme_home_js edgeFadeBox), not from the drawing: the same here.
export function homeFadeBox(c, d) {
  const base = GEO.left + num(c.rowX), gap = tileGap(c), R = num(c.tileSize) || GEO.tile, F = num(c.focusSize) || GEO.focus, P = R + gap;
  if (d === 0) return [base + num(c.focusX), F];
  if (d > 0) return [base + F + gap + 9 + num(c.rowGapAfter) + (d - 1) * P, R];
  return [base - 2 * gap - num(c.rowGapBefore) - R + (d + 1) * P, R];
}

// Zhi's edgeFadeOp: tileEdgeFade by the tile's centre (same curve as the console).
export function edgeFadeOp(c, left, width) {
  if (!on(c, 'tileEdgeFade')) return 1;
  const x = left + width / 2, inset = num(c.tileEdgeFadeInset), min = Math.min(1, Math.max(0, num(c.tileEdgeFadeMin)));
  const L = num(c.tileEdgeFadeLeft), R = num(c.tileEdgeFadeRight);
  let t = 1;
  if (L > 0) t = Math.min(t, (x - inset) / L);
  if (R > 0) t = Math.min(t, (W - inset - x) / R);
  t = Math.min(1, Math.max(0, t));
  return Math.round((min + (1 - min) * t * t * (3 - 2 * t)) * 1000) / 1000;
}

const BAR_BTNS = ['padInfo', 'trophyBtn', 'powerBtn']; // nearest to Search first
const BAR_ICON_X = { search: 1358, settings: 1462, profile: 1566 };
const tabsAligned = (c) => c.tabsAlign === 'left' || c.tabsAlign === 'center' || c.tabsAlign === 'right';

// Zhi's barIconsInBar: the stock icons still drawn in the bar (not hidden, not detached, not moved out with iconsNav).
export function barIconsInBar(c) {
  const part = { center: 0.5, right: 1, left: 0 }[c.tabsAlign] || 0;
  let start = 84 + num(c.tabsX);
  if (part > 0) start += ((num(c.tabsWidth) > 0 ? num(c.tabsWidth) : 1752) - 600) * part;
  const nav = c.iconsNav !== false;
  return ['search', 'settings', 'profile'].filter((p) => {
    if (on(c, 'hide' + p[0].toUpperCase() + p.slice(1)) || on(c, p + 'Detached')) return false;
    const y = 35 + num(c.iconsY) + num(c[p + 'Y']);
    const x = BAR_ICON_X[p] + num(c.iconsX) - num(c.clockGap) + num(c[p + 'X']);
    return !(nav && (y > 130 || x + 52 < start));
  });
}

// Zhi's barBtnW: the width of a bar button (the controller grows with its battery parts).
export function barBtnW(id, c) {
  if (id !== 'padInfo') return 104;
  const fs = num(c.padInfoFontSize) || 24, mode = c.padInfoBattery || 'both';
  const sz = num(c.padInfoSize) || num(c.iconSize) || 38;
  if (mode === 'inside') return 32 + sz;
  return 32 + sz + (mode !== 'text' ? 8 + Math.round(sz * 0.8) : 0) + (mode !== 'icon' ? 6 + Math.round(fs * 2.7) : 0);
}

function sum(list, c, ref) {
  let s = 0;
  for (const [k, f] of list || []) s += f * (num(c[k]) - num(ref[k]));
  return s;
}

// The guessed box of element e for values c; stock = the catalog's stock values (Zhi's guesses were measured with them).
export function guessBox(e, c, stock) {
  if (e.id === 'tiles') {
    const fs = num(c.focusSize) || GEO.focus;
    return [0, rowTop(c) + Math.min(0, num(c.focusY)), W, Math.max(fs + Math.max(0, num(c.focusY)), num(c.tileSize) || GEO.tile)];
  }
  if (e.id === 'focus') { const [x, w] = slotX(c, 0); return [Math.round(x), rowTop(c) + num(c.focusY), w, w]; }
  if (e.free && on(c, e.free)) return [num(c[e.free + 'X']), num(c[e.free + 'Y']), 104, 56];
  if (e.id === 'ownClock') {
    const fs = num(c.ownClockFontSize) || 31;
    return [num(c.ownClockX), num(c.ownClockY), num(c.ownClockWidth) || 280,
      fs * 1.3 + (on(c, 'ownClockDate') ? (num(c.ownClockDateFontSize) || 17) * 1.3 + num(c.ownClockDateGap) : 0)];
  }
  if (e.bar) {
    // in the bar, left of the first stock icon still there (right to left: controller, trophies, power)
    const inBar = barIconsInBar(c);
    let sx, sy = 35 + num(c.iconsY) + num(c.searchY);
    if (inBar.includes('search')) { const s = guessBox(BY.search, c, stock); sx = s[0]; sy = s[1]; }
    else sx = 1670 - 104 * inBar.length + num(c.iconsX) - num(c.clockGap) + num(c.searchX);
    let bx = sx;
    for (const id of BAR_BTNS) {
      if (!on(c, BY[id].on)) continue;
      bx -= barBtnW(id, c);
      if (id === e.id) break;
    }
    const b = [bx + num(c[e.mx]) - num(c.searchX), sy + num(c[e.my]) - num(c.searchY), barBtnW(e.id, c), 56];
    if (e.id !== 'padInfo') { const sc = num(c[e.id + 'Scale']) || 1; b[0] += (sc - 1) * b[2]; b[1] += (sc - 1) * b[3] / 2; }
    return b;
  }
  if (e.id === 'folderStrip') {
    const fsz = num(c.foldersStripSize) || 120, gap = c.foldersStripGap === '' ? 16 : num(c.foldersStripGap);
    const fx = GEO.left + num(c.rowX) + num(c.foldersStripX), top = rowTop(c) + num(c.focusY);
    const fy = (on(c, 'foldersStripAbove') ? top - fsz - 90 : top + (num(c.focusSize) || 168) + 54) + num(c.foldersStripY);
    const fit = Math.max(1, Math.floor((W - fx - 40) / (fsz + gap)));
    const n = num(c.foldersStripMax) > 0 ? Math.min(num(c.foldersStripMax), fit) : Math.min(fit, 6);
    return [fx, fy, n * fsz + (n - 1) * gap, fsz];
  }
  if (e.id === 'folderTitle') {
    const th = num(c.folderTitleSize) || 72;
    return [num(c.folderTitleX), num(c.folderTitleY), Math.max(200, th * 0.62 * 12), th * 1.3];
  }
  const b = e.guess.slice();
  b[0] += sum(e.dx, c, stock);
  b[1] += sum(e.dy, c, stock);
  if (e.id === 'tabs' && tabsAligned(c)) { b[0] = 84 + num(c.tabsX); b[2] = num(c.tabsWidth) || 1752; }
  return b;
}

// The box drawn for e: the guess, or the console's measure moved by what changed since (themes contract r2 6.3).
// measured = {id: [x,y,w,h]} taken with the saved values `saved`, or null.
export function box(e, c, stock, measured, saved) {
  const g = guessBox(e, c, stock);
  const id = e.parent && !(measured && measured[e.id]) ? e.parent : e.id;
  const m = measured && measured[id];
  if (!m || !saved) return { b: clampMin(g), measured: false };
  // Home measures the row's wrapper, which focusY does not move (it shifts the focused tile alone)
  const ref = id === 'tiles' ? rowWrapper(saved) : guessBox(id === e.id ? e : BY[id], saved, stock), yOnly = !!BY[id].measureY;
  if (id !== e.id) { // the focused tile follows its row's measure
    const d = [yOnly ? 0 : m[0] - ref[0], m[1] - ref[1]];
    return { b: clampMin([g[0] + d[0], g[1] + d[1], g[2], g[3]]), measured: true };
  }
  if (yOnly) return { b: clampMin([g[0], m[1] + g[1] - ref[1], g[2], m[3] + g[3] - ref[3]]), measured: true };
  return { b: clampMin([m[0] + g[0] - ref[0], m[1] + g[1] - ref[1], m[2] + g[2] - ref[2], m[3] + g[3] - ref[3]]), measured: true };
}
const rowWrapper = (c) => [0, rowTop(c), W, Math.max(num(c.focusSize) || GEO.focus, num(c.tileSize) || GEO.tile)];
const clampMin = (b) => [b[0], b[1], Math.max(8, b[2]), Math.max(8, b[3])];

// Whether e is drawn at all (its switch off, its layer off) and whether it is hidden by a theme field (drawn faded).
export function shown(e, c, layers) {
  if (e.on && !on(c, e.on)) return false;
  if (e.layer && !(layers && (layers[e.layer] || layers[e.id]))) return false; // layers[id]: shown alone (a focused folder's title)
  if (e.id === 'folderTitle' && c.foldersTitle === false) return false;
  if (e.id === 'clock' && on(c, 'ownClock')) return false;
  return true;
}
export const hidden = (e, c) => !!(e.hide && on(c, e.hide)) || !!(e.parent && BY[e.parent].hide && on(c, BY[e.parent].hide));

// Zhi's text shadow (shadowOf): a dark copy shifted round(px/2) right and down; '' when off.
export function textShadow(c) {
  let px = num(c.textShadow);
  if (!(px > 0)) return '';
  px = Math.max(1, Math.round(px / 2));
  const m = /^#([0-9a-f]{6})/i.exec(c.textShadowColor || '#000000'), n = m ? parseInt(m[1], 16) : 0;
  const a = c.textShadowOpacity == null || c.textShadowOpacity === '' ? 0.7 : num(c.textShadowOpacity);
  return `${px}px ${px}px 0 rgba(${n >> 16},${(n >> 8) & 255},${n & 255},${a})`;
}

// Zhi's magnet: snap a moving box's edges/centre to the targets within limit px; {d, at} or null.
export function magnet(pos, size, targets, limit) {
  let best = null;
  for (const off of [0, size / 2, size]) for (const t of targets) {
    const d = t - (pos + off);
    if (Math.abs(d) <= limit && (!best || Math.abs(d) < Math.abs(best.d))) best = { d, at: t };
  }
  return best;
}

// The row as the Home shows it (themes contract r2 8.2): Games or Media items in row order, the pinned order first, folders
// at their place, folder games taken out. games = [{id, space, row}], layout = the Layout data. -> [{id} | {folder}].
export function rowItems(games, layout, space, defPos = 1) {
  const list = games.filter((g) => (g.space || 'game') === space);
  const known = list.filter((g) => g.row >= 0).sort((a, b) => a.row - b.row);
  const rest = list.filter((g) => !(g.row >= 0));
  let ids = [...known, ...rest].map((g) => g.id);
  const pins = ((layout && layout.order && layout.order[space]) || []).filter((id) => ids.includes(id));
  ids = [...pins, ...ids.filter((id) => !pins.includes(id))];
  const folders = ((layout && layout.folders) || []).filter((f) => (f.space || 'game') === space);
  const inFolder = new Set(folders.flatMap((f) => f.titles));
  const items = ids.filter((id) => !inFolder.has(id)).map((id) => ({ id }));
  for (const f of folders) items.splice(Math.min(items.length, Math.max(0, f.pos == null || f.pos < 0 ? num(defPos) : f.pos)), 0, { folder: f });
  return items;
}
