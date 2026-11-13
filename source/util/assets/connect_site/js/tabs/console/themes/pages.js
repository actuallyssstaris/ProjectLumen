/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Themes editor: which catalog groups each editor page shows (Zhi's editor TABS, in his order; themes contract r2 7.2), the
// split of the "hide" group between pages, Zhi's Advanced-only fields and the "basic" fields of each preview element.
// Pure data and functions (no DOM): the Node tests in the scratchpad load this file as it is.

// id, site icon, catalog groups; hide = the keys of the "hide" group this page takes; keys = single fields taken from elsewhere.
export const PAGES = [
  { id: 'screen', icon: 'monitor' },
  { id: 'background', icon: 'wallpaper', groups: ['background', 'system background'] },
  { id: 'row', icon: 'grid', groups: ['row', 'focus frame', 'tile name', 'tiles'], hide: ['hideStore', 'hideAllApps', 'hideGallery', 'hideTileName', 'hideTiles'], boolOnly: ['tiles'] },
  { id: 'top', icon: 'paneltop', groups: ['tabs', 'top icons', 'clock', 'own clock', 'avatar'], hide: ['hideTabs', 'hideSearch', 'hideSettings', 'hideProfile', 'hideClock'] },
  { id: 'hub', icon: 'appwindow', groups: ['game hub'], hideRest: true },
  // ★ the custom tab icons follow a slot, not a name: only Layout > Tabs shows them, each under its live tab name (r3 finding 6)
  { id: 'layout', icon: 'layers', groups: ['folders'], keys: ['folderMenu', 'aniketos_tabsCustom1Icon', 'aniketos_tabsCustom2Icon'] },
  { id: 'pictures', icon: 'image' },
  { id: 'text', icon: 'file', groups: ['font', 'shadows'] },
  { id: 'system', icon: 'settings', groups: ['system screens', 'native panels', 'options menu'] },
  { id: 'extras', icon: 'sparkles', groups: ['experimental'], kept: true },
  { id: 'aniketos', icon: 'house', groups: ['aniketos'], ours: true },
  { id: 'tools', icon: 'wrench' },
];
export const PAGE_IDS = PAGES.map((p) => p.id);

// Zhi's ADV_ONLY: shown only with Advanced on.
export const ADV_ONLY = /^(bgCleanTry|fixDetails|measureScreen|rowFastRepeat|rowRepeatWindow|fakeTrophiesFast|iconsNav)$/;
// Zhi's RGB_KEY: the focus colours are three Num fields shown as one colour control on the R field.
export const RGB_KEY = /^focus(Line|Glow)R$/;
export const RGB_FOLDED = /^focus(Line|Glow)[GB]$/;
// Fields that name a system icon or an uploaded .png (Zhi's card(): an icon picker).
export const ICON_KEY = /^(search|settings|powerBtn|trophyBtn|padInfo)Icon$|^tabs(Game|Media)Icon$|^aniketos_tabsCustom\d+Icon$|^tabsGroup(Left|Right)$/;

// Zhi's ICON_GROUPS: one button per top-bar icon on the Top bar page, each opening a window with only its fields.
export const ICON_GROUPS = [
  { id: 'powerBtn', on: 'powerBtnOn', sym: 'powerBtnIcon', keys: ['powerBtnOn', 'powerBtnIcon', 'powerBtnScale', 'powerBtnOpacity', 'powerBtnX', 'powerBtnY'] },
  { id: 'trophyBtn', on: 'trophyBtnOn', sym: 'trophyBtnIcon', keys: ['trophyBtnOn', 'trophyBtnIcon', 'trophyBtnScale', 'trophyBtnOpacity', 'trophyBtnX', 'trophyBtnY'] },
  { id: 'padInfo', on: 'padInfoOn', sym: 'padInfoIcon', keys: ['padInfoOn', 'padInfoIcon', 'padInfoSize', 'padInfoOpacity', 'padInfoColor', 'padInfoBattery', 'padInfoFontSize', 'padInfoLowColor', 'padInfoX', 'padInfoY'] },
  { id: 'search', hide: 'hideSearch', sym: 'searchIcon', keys: ['hideSearch', 'searchIcon', 'searchScale', 'searchX', 'searchY', 'searchDetached', 'searchDetachedX', 'searchDetachedY'] },
  { id: 'settings', hide: 'hideSettings', sym: 'settingsIcon', keys: ['hideSettings', 'settingsIcon', 'settingsScale', 'settingsX', 'settingsY', 'settingsDetached', 'settingsDetachedX', 'settingsDetachedY'] },
  { id: 'profile', hide: 'hideProfile', keys: ['hideProfile', 'profileScale', 'profileX', 'profileY', 'profileDetached', 'profileDetachedX', 'profileDetachedY'] },
];

// Zhi's MODULE_FIELDS / BASIC, cut to what AniketosHEN applies: the side panel of a selected preview element shows its own
// move/size/hide fields, then "basic", then the rest under More. Fields the catalog does not support are left out at run time.
export const ELEMENT_FIELDS = {
  tabs: { basic: ['tabsSpacing', 'tabsFontSize', 'tabsColor', 'tabsIconsOn', 'tabsIconSize', 'tabsPillOn'],
    more: ['tabsAlign', 'tabsWidth', 'tabsFontStyle', 'tabsInactiveOpacity', 'tabsSameWeight', 'tabsGameIcon', 'tabsMediaIcon',
      'tabsPillColor', 'tabsPillOpacity', 'tabsPillCorners', 'tabsPillPadX', 'tabsPillPadY', 'tabsPillBorderColor', 'tabsPillBorderWidth', 'tabsPillTextColor',
      'tabsGroup', 'tabsGroupLeft', 'tabsGroupRight', 'tabsGroupIconSize', 'tabsGroupIconGap', 'tabsGroupIconColor', 'tabsGroupIconOpacity', 'tabsGroupBgOn', 'tabsGroupBg',
      'tabsGroupBgOpacity', 'tabsGroupHeight', 'tabsGroupPadding', 'tabsGroupCorners'] },
  search: { basic: ['searchIcon', 'iconSize', 'hideIconLabels'], more: ['searchScale', 'searchDetached', 'iconsX', 'iconsY', 'iconsNav'] },
  settings: { basic: ['settingsIcon', 'iconSize', 'hideIconLabels'], more: ['settingsScale', 'settingsDetached', 'iconsX', 'iconsY', 'iconsNav'] },
  profile: { basic: ['iconSize', 'hideIconLabels', 'avatarOn', 'avatar'], more: ['profileScale', 'profileDetached', 'iconsX', 'iconsY', 'iconsNav'] },
  powerBtn: { basic: ['powerBtnIcon'], more: ['powerBtnScale', 'powerBtnOpacity', 'iconSize', 'iconsX', 'iconsY'] },
  trophyBtn: { basic: ['trophyBtnIcon'], more: ['trophyBtnScale', 'trophyBtnOpacity', 'iconSize', 'iconsX', 'iconsY'] },
  padInfo: { basic: ['padInfoIcon', 'padInfoBattery', 'padInfoColor'], more: ['padInfoSize', 'padInfoOpacity', 'padInfoFontSize', 'padInfoLowColor', 'iconSize', 'iconsX', 'iconsY'] },
  clock: { basic: ['clockFontSize', 'clockColor'], more: ['clockFontStyle', 'clockGap', 'iconsX', 'iconsY'] },
  ownClock: { basic: ['ownClockFontSize', 'ownClockColor', 'ownClock24h', 'ownClockDate'],
    more: ['ownClockAlign', 'ownClockFontStyle', 'ownClockSeconds', 'ownClockDateFormat', 'ownClockDateFontSize', 'ownClockDateColor', 'ownClockDateGap', 'aniketos_clockRainbow'] },
  tiles: { basic: ['tileSize', 'focusSize', 'rowTileGap', 'tileCorners', 'rowMaxGames', 'tileEdgeFade', 'tileEdgeFadeLeft', 'tileEdgeFadeRight', 'tileEdgeFadeMin'],
    more: ['rowGapBefore', 'rowGapAfter', 'hubOffset', 'fixDetails', 'rowSpeed', 'animationSpeed', 'tileEdgeFadeInset', 'tileEdgeFadeFocused', 'customTilesOn', 'tileAnimOn',
      'hideStore', 'hideAllApps', 'hideGallery', 'textShadow', 'textShadowColor'] },
  focus: { basic: ['hideFocus', 'focusLineColorOn', 'focusLineR', 'focusThickness', 'hideGlow'],
    more: ['tileSize', 'tileCorners', 'focusGap', 'focusCorners', 'focusLineAlpha', 'focusGlowColorOn', 'focusGlowR', 'focusGlowAlpha', 'focusAnimated', 'focusShimmerSpeed', 'focusRainbow',
      'aniketos_focusSyncBackground', 'customTilesOn'] },
  tileName: { basic: ['hidePS5Icon', 'tileNameColor', 'tileNameScale'], more: ['tileNameFontStyle', 'textShadow', 'textShadowColor', 'textShadowOpacity'] },
  folderStrip: { basic: ['foldersStripMax', 'foldersStripGap', 'foldersStripAbove', 'foldersOpenWithX'],
    more: ['foldersRingColor', 'foldersRingWidth', 'foldersStripBgOn', 'foldersStripBg', 'foldersStripBgOpacity', 'foldersStripBgPadding', 'foldersStripBgCorners',
      'foldersPosition', 'foldersColor', 'foldersAlpha', 'foldersHideName', 'foldersNameSize', 'foldersNameX', 'foldersNameY', 'folderMenu'] },
  folderTitle: { basic: ['foldersTitle', 'folderTitleSize', 'folderTitleColor'], more: [] },
  hubTitle: { basic: ['titleFontSize', 'titleColor'], more: ['titleFontStyle', 'titleAlign', 'textShadow', 'textShadowColor', 'hubOffset'] },
  hubButtons: { basic: ['hideMediaButtons', 'hideMore', 'hideHints'], more: [] },
};

// key -> page id for every supported, non-personal catalog field; what no page takes goes to "extras" (never lost).
export function pageMap(fields) {
  const out = new Map();
  const take = (key, page) => { if (!out.has(key)) out.set(key, page); };
  const ok = (f) => f.supported && !f.personal;
  for (const p of PAGES) {
    for (const k of p.keys || []) take(k, p.id);
    for (const k of p.hide || []) take(k, p.id);
  }
  for (const p of PAGES) {
    for (const f of fields) {
      if (!ok(f) || !(p.groups || []).includes(f.group) || f.group === 'hide') continue;
      if ((p.boolOnly || []).includes(f.group) && f.type !== 'bool') continue;
      take(f.key, p.id);
    }
    if (p.hideRest) for (const f of fields) if (ok(f) && f.group === 'hide') take(f.key, p.id);
  }
  for (const f of fields) if (ok(f)) take(f.key, 'extras');
  for (const k of [...out.keys()]) if (!fields.some((f) => f.key === k && ok(f))) out.delete(k);
  return out;
}

// The sections of one page: [{group, fields: [catalog field...]}] in catalog order, the focus G/B fields folded into R.
export function pageSections(fields, map, pageId, { advanced = true, query = '' } = {}) {
  const q = String(query).trim().toLowerCase();
  const groups = new Map();
  for (const f of fields) {
    if (map.get(f.key) !== pageId || RGB_FOLDED.test(f.key)) continue;
    if (!advanced && ADV_ONLY.test(f.key)) continue;
    if (q && !f.key.toLowerCase().includes(q) && !(f.label || '').toLowerCase().includes(q)) continue;
    if (!groups.has(f.group)) groups.set(f.group, []);
    groups.get(f.group).push(f);
  }
  return [...groups].map(([group, list]) => ({ group, fields: list }));
}

// Field search over every page: [{page, field}] whose label or key contains the query.
export function searchFields(fields, map, query, labelOf) {
  const q = String(query).trim().toLowerCase();
  if (!q) return [];
  return fields.filter((f) => map.has(f.key) && !RGB_FOLDED.test(f.key) &&
    (f.key.toLowerCase().includes(q) || String(labelOf ? labelOf(f.key) : '').toLowerCase().includes(q)))
    .map((f) => ({ page: map.get(f.key), field: f }));
}

// Zhi's packUsed: a picture/font/icon field goes into a pack only when the theme shows it.
export function packUsed(key, v) {
  const on = (k) => v[k] === true;
  if (key === 'wallpaper') return on('wallpaperOn');
  if (key === 'particlesImage') return on('particlesOn') && !v.particlesStyle;
  const bm = /^(powerBtn|trophyBtn|padInfo)Icon$/.exec(key);
  if (bm) return on(bm[1] + 'On');
  if (/^tabsGroup(Left|Right)$/.test(key)) return on('tabsGroup');
  if (/^tabs(Game|Media)Icon$|^aniketos_tabsCustom\d+Icon$/.test(key)) return on('tabsIconsOn');
  if (key === 'aniketos_shellBgImage') return on('aniketos_shellBgImageOn');
  if (key === 'aniketos_wallpaperPicture') return on('wallpaperOn');
  return true;
}

const KIND_EXT = { wallpapers: /\.(mp4|m4v|png|jpe?g)$/i, icons: /\.png$/i, fonts: /\.(ttf|otf)$/i }; // contract r2 3.4

// The files a pack of this theme carries (themes contract 3.2: enabled File fields, avatars never; bare names only, as the
// pack writer rewrites absolute values to their names). Icon fields count only when they name a .png.
export function packFiles(fields, v) {
  const out = [], seen = new Set();
  const add = (kind, name) => { const p = `assets/${kind}/${name}`; if (!seen.has(p)) { seen.add(p); out.push({ kind, name, path: p }); } };
  for (const f of fields) {
    const val = v[f.key];
    if (typeof val !== 'string' || !val || f.personal || !packUsed(f.key, v)) continue;
    const name = val.replace(/^.*\//, '');
    // a File value is a file only with its kind's extension (icon fields also take system icon names: 'game', 'l1')
    if (f.type === 'file' && f.asset && f.asset !== 'avatars' && KIND_EXT[f.asset] && KIND_EXT[f.asset].test(name)) add(f.asset, name);
    else if (f.type !== 'file' && ICON_KEY.test(f.key) && /\.png$/i.test(name)) add('icons', name);
  }
  return out;
}
