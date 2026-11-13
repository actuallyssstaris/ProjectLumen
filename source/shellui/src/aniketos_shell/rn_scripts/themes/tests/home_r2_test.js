// Smoke test of the round-2 Home theme modules (contract r2, 8.2): folders,
// order, covers, tab icons and group, bar extras, the moved-icon focus
// layer, the runtime's component guard and the 5.50 path. Mock React /
// react-native / JSX runtime, the scripts evaluated in the injector's order
// (prelude stand-in, theme config, runtime, Home modules, our Home script).
// usage: node home_r2_test.js
'use strict';
const fs = require('fs'), path = require('path'), assert = require('assert');

const HERE = __dirname;
function source(file) {
  const s = fs.readFileSync(file, 'utf8');
  for (let i = 0; i < s.length; i++)
    assert.ok(s.charCodeAt(i) < 0x7f, file + ': byte ' + i + ' is not ASCII');
  assert.strictEqual(s.split(')JS"').length, 2, file + ': one )JS" delimiter');
  return s.slice(s.indexOf('R"JS(') + 5, s.lastIndexOf(')JS"'));
}
const RUNTIME = source(path.join(HERE, '..', 'theme_runtime_js.inc'));
const HOME = ['theme_home_js.inc', 'theme_tiles_js.inc', 'theme_folders_js.inc', 'theme_bar_js.inc']
  .map((f) => source(path.join(HERE, '..', f))).join('\n');
const OURS = source(path.join(HERE, '..', '..', 'home_inject_js.inc'));

// the r2 fields at their stock values (fields.def), with R1's
const STOCK = {
  tileSize: 106, focusSize: 168, tileCorners: 16, rowOffsetY: 0, focusX: 0, focusY: 0, rowX: 0,
  tabsColor: '', tabsAlign: '', tabsWidth: 1752, tabsX: 0, tabsY: 0, tabsSpacing: 64,
  tabsInactiveOpacity: 0.6, tabsPillOn: false, tabsPillTextColor: '', iconsX: 0, iconsY: 0,
  iconSize: 0, searchX: 0, searchY: 0, settingsX: 0, settingsY: 0, profileX: 0, profileY: 0,
  searchScale: 1, settingsScale: 1, profileScale: 1, clockGap: 0, hideSearch: false,
  hideSettings: false, hideProfile: false,
  tabsIconsOn: false, tabsIconSize: 48, tabsGameIcon: 'game', tabsMediaIcon: 'music_and_video',
  aniketos_tabsCustom1Icon: '', aniketos_tabsCustom2Icon: '', tabsGroup: false,
  tabsGroupLeft: 'l1', tabsGroupRight: 'r1', tabsGroupIconSize: 40, tabsGroupIconGap: 16,
  tabsGroupIconColor: '', tabsGroupIconOpacity: 1, tabsGroupBgOn: true, tabsGroupBg: '#000000',
  tabsGroupBgOpacity: 0.5, tabsGroupHeight: 72, tabsGroupPadding: 16, tabsGroupCorners: 36,
  searchIcon: '', settingsIcon: '', powerBtnOn: false, powerBtnIcon: '', powerBtnX: 0,
  powerBtnY: 0, powerBtnScale: 1, powerBtnOpacity: 1, trophyBtnOn: false, trophyBtnIcon: '',
  trophyBtnX: 0, trophyBtnY: 0, trophyBtnScale: 1, trophyBtnOpacity: 1, padInfoOn: false,
  padInfoIcon: '', padInfoBattery: 'both', padInfoFontSize: 24, padInfoColor: '',
  padInfoLowColor: '#ff5050', padInfoX: 0, padInfoY: 0, padInfoSize: 0, padInfoOpacity: 1,
  searchDetached: false, searchDetachedX: 1500, searchDetachedY: 960, settingsDetached: false,
  settingsDetachedX: 1620, settingsDetachedY: 960, profileDetached: false, profileDetachedX: 1740,
  profileDetachedY: 960, iconsNav: true, folderMenu: true, foldersPosition: 1,
  foldersOpenWithX: true, foldersStripAbove: false, foldersRingColor: '', foldersRingWidth: 4,
  foldersColor: '', foldersAlpha: 1, foldersStripMax: 0, foldersHideName: false,
  foldersTitle: true, folderTitleX: 172, folderTitleY: 560, folderTitleSize: 72,
  folderTitleColor: '', foldersNameSize: 54, foldersNameX: 0, foldersNameY: 0,
  foldersStripBgOn: true, foldersStripBg: '', foldersStripBgOpacity: 0.6,
  foldersStripBgPadding: 16, foldersStripBgCorners: 24, foldersStripX: 0, foldersStripY: 0,
  foldersStripSize: 120, foldersStripGap: 16, customTilesOn: false, customBgOn: false
};
const EMPTY = { dir: '/user/data/AniketosHEN/covers/', files: [], folderIcons: [], folders: [],
                defaultIcon: '', order: { game: [], media: [] }, covers: {}, backgrounds: {},
                video: '', strings: { power: 'Power', rest: 'Rest', restart: 'Restart', off: 'Off',
                                      trophies: 'Trophies', folder: 'Folder',
                                      folderRename: 'Rename folder', folderDelete: 'Delete folder' } };

const EL = Symbol.for('react.element');
function mocks() {
  const React = {
    createElement(type, props, ...kids) {
      const p = Object.assign({}, props);
      const key = p.key; delete p.key;
      if (kids.length) p.children = kids.length === 1 ? kids[0] : kids;
      return { $$typeof: EL, type, key: key == null ? null : key, props: p };
    },
    cloneElement(el, extra) { return Object.assign({}, el, { key: extra.key != null ? extra.key : el.key,
                                                              props: Object.assign({}, el.props, extra) }); },
    isValidElement: (e) => !!e && e.$$typeof === EL,
    memo: (type) => type, Fragment: Symbol.for('react.fragment'), Component: function () {},
    useState: (v) => [typeof v === 'function' ? v() : v, () => {}], useEffect: () => {},
    useRef: () => ({ current: null }), useMemo: (f) => f(), useCallback: (f) => f,
  };
  const jsxRuntime = {
    Fragment: React.Fragment,
    jsx: (type, props, key) => ({ $$typeof: EL, type, key: key == null ? null : key, props }),
    jsxs: (type, props, key) => ({ $$typeof: EL, type, key: key == null ? null : key, props }),
  };
  const Icon = function IconPS() { return null; };
  Icon.getImageProps = ({ iconId }) => ({ source: { uri: 'cxml://icon/' + iconId } });
  const rn = {
    AppRegistry: { runApplication() {}, registerComponent() {} },
    StyleSheet: { create: (o) => o },
    FontSizePS: { SizeXSmall: 18, SizeSmall: 21, SizeNormal: 24, SizeLarge: 27, SizeXLarge: 30 },
    View: 'View', Text: 'Text', Image: 'Image', IconPS: Icon, NativeModules: {},
    findNodeHandle: () => 77,
    Animated: { spring: (v, c) => c, timing: (v, c) => c },
  };
  return { React, jsxRuntime, rn };
}
/* every console line of the scripts (async ones too) lands here; ours
   still print */
const LOGS = [];
const printLog = console.log;
console.log = (m) => { const line = String(m); LOGS.push(line); if (!/^ANIKETOS/.test(line)) printLog(line); };
function boot(values, layout, opts) {
  opts = opts || {};
  for (const k of ['__aniketosThemeRT', '__aniketosTheme', '__aniketos', '__aniketosConfig',
                   '__aniketosModules', '__aniketosDiag'])
    delete globalThis[k];
  const listeners = [], logs = LOGS;
  globalThis.__aniketosModules = (cb) => { listeners.push(cb); };
  globalThis.__aniketosDiag = () => { const d = () => {}; d.summary = () => {}; return d; };
  const realLog = console.log;
  console.log = (m) => logs.push(String(m));
  try {
    globalThis.__aniketosTheme = { app: 'home', name: 'R2Test', values: values, layout: layout, debug: false };
    (0, eval)(RUNTIME);
    if (opts.extra) opts.extra(globalThis.__aniketosThemeRT);
    (0, eval)(HOME);
    globalThis.__aniketosConfig = Object.assign({ app: 'home', tabs: [], icon: '', glyph: '',
      presence: '', clock: null, stockCaptions: {}, tileRounding: -1, webTiles: { rev: 1, tiles: [] },
      gameIcons: {}, theme: true }, opts.config || {});
    (0, eval)(OURS);
  } finally { console.log = realLog; }
  const feed = (exports, id) => {
    const real = console.log;
    console.log = (x) => logs.push(String(x));
    try { for (const l of listeners) l({ exports }, id); } finally { console.log = real; }
  };
  const quiet = (fn) => {
    const real = console.log;
    console.log = (x) => logs.push(String(x));
    try { return fn(); } finally { console.log = real; }
  };
  return { T: globalThis.__aniketosThemeRT, A: globalThis.__aniketos, feed, logs, quiet };
}
function start(t, M, jsx) {
  t.feed(M.React, 1);
  t.feed(M.rn, 2);
  if (jsx !== false) t.feed(M.jsxRuntime, 3);
  // the top bar's sheet: its container is the Home's root
  t.quiet(() => M.rn.StyleSheet.create({ container: { flex: 1 }, spaceSwitcherWrapper: { marginLeft: 84 },
                                         systemWrapper: { marginRight: 84 } }));
}
const rec = (id, extra) => Object.assign({ titleId: id, titleName: 'Name ' + id,
  icon0PathWithTs: '/user/appmeta/' + id + '/icon0.png', pic0PathWithTs: '/user/appmeta/' + id + '/pic0.png',
  hubAppUri: 'pshome:gamehub?titleId=' + id, deeplinkUri: 'psgm:play?id=' + id, conceptInfo: {} }, extra || {});
const ROW = ['PPSA00001', 'PPSA00002', 'PPSA00003', 'PPSA00004', 'NPXS40071'].map((id) => rec(id));
const ALL = ['PPSA00001', 'PPSA00002', 'PPSA00003', 'PPSA00004', 'PPSA00005', 'PPSA00006'].map((id) => rec(id));
function accessor() {
  let ctx = 0;
  const conds = {};
  const acc = {
    createAdapter: () => ({ ctxId: ++ctx + 100 }),
    deleteAdapter: () => Promise.resolve(),
    setSearchCondition(c, cond) { conds[c] = cond; return Promise.resolve(); },
    getItems(c) {
      const cond = conds[c] || {};
      const items = cond.contentLimit === 1000 ? (cond.filterTypeDispLocationSpace === 'game' ? ALL : [])
                                               : ROW;
      return Promise.resolve({ items: items.slice() });
    },
  };
  return { spaceIds: ['game', 'media'], textBySpaceId: { game: 'Games', media: 'Media' },
           AppBrowseItemAccessor: acc };
}
const ids = (items) => items.map((r) => r.titleId).join(',');
function walk(el, f) {
  if (Array.isArray(el)) return el.forEach((e) => walk(e, f));
  if (!el || typeof el !== 'object' || el.$$typeof !== EL) return;
  f(el);
  walk(el.props && el.props.children, f);
}
function keysOk(list, where) {
  for (const el of list) if (el && el.$$typeof === EL) assert.ok(el.key != null, where + ': element without key');
}
const pending = [];

// ---- 1. stock values and an empty layout: nothing changes ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK), EMPTY);
  start(t, M);
  const mod = accessor();
  const getItems = mod.AppBrowseItemAccessor.getItems;
  t.feed(mod, 10);
  const icons = { Search: function Search() {}, Settings: function Settings() {}, Profile: function Profile() {} };
  const before = Object.assign({}, icons);
  t.feed(icons, 11);
  assert.strictEqual(icons.Search, before.Search, 'Search untouched');
  assert.strictEqual(icons.Profile, before.Profile, 'Profile untouched');
  assert.ok(M.jsxRuntime.jsx.__aniketosTheme, 'stock: jsx wrapped (round 4: boxes and row)');
  assert.strictEqual(t.T.fronts.length, 0, 'stock: nothing over the Home');
  pending.push(mod.AppBrowseItemAccessor.getItems(1).then((res) => {
    assert.strictEqual(ids(res.items), ids(ROW), 'stock: the row as the Home gave it');
    assert.ok(t.logs.some((l) => /\|row\|game=PPSA00001,PPSA00002/.test(l)), 'row report');
    assert.strictEqual(t.T.errors, 0);
    assert.notStrictEqual(mod.AppBrowseItemAccessor.getItems, getItems, 'row report hook');
    console.log('ok: stock values and an empty layout leave the Home as it is');
  }));
}

// ---- 2. folders: records in the app list, the strip, the tile, the menu ----
{
  const M = mocks();
  const layout = Object.assign({}, EMPTY, { folders: [{ name: 'Shooters', space: 'game', pos: 1, icon: '',
    color: '#24345a', alpha: null, titles: ['PPSA00002', 'PPSA00003'] }] });
  const t = boot(Object.assign({}, STOCK), layout);
  start(t, M);
  const mod = accessor();
  t.feed(mod, 10);
  const menuMod = { fetchExperienceOptionsByTitleId: (id) => Promise.resolve([{ id: 'MENU_ID_APPLICATION_DELETE' }]),
                    useExperienceOptionsMenu: (a) => a };
  t.feed(menuMod, 12);
  t.feed({ useLink: (link) => () => t.logs.push('launch ' + link) }, 13);
  const acc = mod.AppBrowseItemAccessor;
  /* the Home's own condition: the user (every title is read 1.5 s later) */
  acc.setSearchCondition(5, { userId: 1, contentLimit: 12, filterTypeDispLocationSpace: 'game' });
  pending.push(new Promise((ok) => setTimeout(ok, 1700)).then(() => acc.getItems(5)).then((res) => {
    assert.strictEqual(ids(res.items), 'PPSA00001,AKFLD0001,PPSA00004,PPSA00005,NPXS40071',
                       'folder at pos 1, its games out, the place left filled from every title (same count)');
    const f = res.items[1];
    assert.strictEqual(f.titleName, 'Shooters');
    assert.strictEqual(f.icon0PathWithTs, '/user/appmeta/PPSA00002/icon0.png', 'first game icon');
    assert.ok(t.logs.some((l) => /\|row\|game=PPSA00001,F:Shooters,/.test(l)), 'row report with the folder');
    /* our tabs' rows never get folders */
    /* (the scripts read __aniketos when called; the later parts of this
       test made a new one) */
    globalThis.__aniketos.tabCtx[9] = 'c1';
    return acc.getItems(9).then((tab) => {
      assert.strictEqual(ids(tab.items), ids(ROW), 'tab row untouched');
      /* the row says the folder is selected */
      const row = t.quiet(() => M.jsxRuntime.jsx('Row', { loadComponents: true, selected: true, spaceId: 'game',
                                                           onFocus: () => 1 }));
      row.props.onFocus({ item: { id: 'AKFLD0001' }, index: 1 });
      /* X opens it */
      const tile = M.jsxRuntime.jsx('Tile', { experience: { id: 'AKFLD0001' }, onItemPress: () => () => {} });
      t.quiet(() => tile.props.onItemPress()());
      assert.ok(t.logs.some((l) => l === 'ANIKETOS:theme|folder|open=Shooters'), 'open event');
      /* the root gets the front layer, the strip draws the folder's games */
      const root = t.quiet(() => M.jsxRuntime.jsx('View', { style: t.T.roots[0], children: [] }));
      const layer = root.props.children[root.props.children.length - 1];
      assert.strictEqual(layer.key, 'ak-theme-front');
      keysOk(layer.props.children, 'front layer');
      const stripEl = layer.props.children.find((e) => e.key === 'ak-folder-strip');
      const drawn = t.quiet(() => stripEl.type({}));
      const games = [];
      walk(drawn, (e) => { if (e.props && e.props.game) games.push(e.props.game.id); });
      assert.deepStrictEqual(games, ['PPSA00002', 'PPSA00003'], 'strip games');
      walk(drawn, (e) => { if (Array.isArray(e.props.children)) keysOk(e.props.children, 'strip'); });
      /* the open folder's keys: right then X starts the second game */
      const keys = t.quiet(() => M.jsxRuntime.jsx('View', { name: 'AKFLD0001', focusable: true }));
      assert.strictEqual(keys.props.onRightKeyDown({ keyEventType: 'Down' }), false, 'right taken');
      /* the strip's games draw (their useLink), X starts the highlighted one */
      walk(drawn, (e) => { if (e.props && e.props.game) t.quiet(() => e.type(e.props)); });
      t.quiet(() => tile.props.onItemPress()());
      assert.ok(t.logs.includes('launch psgm:play?id=PPSA00003'), 'X starts the second game');
      /* the folder tile's menu: our two rows, ShellUI told first */
      return menuMod.fetchExperienceOptionsByTitleId('AKFLD0001').then((items) => {
        assert.deepStrictEqual(items.map((i) => i.id), ['MENU_ID_ANIKETOS_FOLDER_RENAME', 'MENU_ID_ANIKETOS_FOLDER_DELETE']);
        assert.strictEqual(items[0].actionUrl, 'OnionHEN?ThemeFolderRename');
        assert.ok(t.logs.some((l) => l === 'ANIKETOS:theme|folder|menu=Shooters n=0'), 'menu event');
        return menuMod.fetchExperienceOptionsByTitleId('PPSA00001');
      }).then((items) => {
        assert.strictEqual(items[0].id, 'MENU_ID_APPLICATION_DELETE', 'a game keeps its native menu');
        assert.ok(t.logs.some((l) => l === 'ANIKETOS:theme|folder|game=PPSA00001 space=game in=-'), 'game event');
        /* a strand keeping a folder game as selected gets the folder */
        const strand = t.quiet(() => M.jsxRuntime.jsx('Strand', { selectedItem: 'PPSA00002', data: res.items.map((r) => ({ id: r.titleId })),
                                                                   renderItem() {}, keyExtractor() {} }));
        assert.strictEqual(strand.props.selectedItem, 'AKFLD0001');
        assert.strictEqual(t.T.errors, 0, 'no errors: ' + t.logs.filter((l) => /error/.test(l)).join(' | '));
        console.log('ok: folders (records, fill, strip, keys, menu, strand, tab rows spared)');
      });
    });
  }));
}

// ---- 3. game order and pictures per game ----
{
  const M = mocks();
  const layout = Object.assign({}, EMPTY, {
    order: { game: ['PPSA00004', 'PPSA00003'], media: [] },
    files: ['PPSA00001_1x1_1.png', 'PPSA00001_1x1_2.png', 'PPSA00001_16x9_1.jpg', 'PPSA00003_1x1_1.png'],
    covers: { PPSA00001: { '1x1': 2 }, PPSA00003: { '1x1': 0 } }, backgrounds: { PPSA00001: 1 } });
  const t = boot(Object.assign({}, STOCK, { customTilesOn: true, customBgOn: true }), layout);
  start(t, M);
  const mod = accessor();
  t.feed(mod, 10);
  pending.push(mod.AppBrowseItemAccessor.getItems(7).then((res) => {
    assert.strictEqual(ids(res.items), 'PPSA00004,PPSA00003,PPSA00001,PPSA00002,NPXS40071', 'order: listed first');
    const a = res.items.find((r) => r.titleId === 'PPSA00001');
    assert.strictEqual(a.icon0PathWithTs, '/user/data/AniketosHEN/covers/PPSA00001_1x1_2.png', 'cover 2 chosen');
    assert.strictEqual(a.conceptInfo.iconPathWithTs, a.icon0PathWithTs);
    assert.strictEqual(a.pic0PathWithTs, '/user/data/AniketosHEN/covers/PPSA00001_16x9_1.jpg', 'background');
    const c = res.items.find((r) => r.titleId === 'PPSA00003');
    assert.strictEqual(c.icon0PathWithTs, '/user/appmeta/PPSA00003/icon0.png', '0 = own icon');
    assert.strictEqual(ROW[0].icon0PathWithTs, '/user/appmeta/PPSA00001/icon0.png', 'records copied, not changed');
    console.log('ok: game order and pictures per game (cover choice, own icon, background)');
  }));
}

// ---- 4. tab icons and the tabs group ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK, { tabsIconsOn: true, tabsGroup: true, tabsGroupIconColor: '#ffffff' }), EMPTY);
  start(t, M);
  const text = M.jsxRuntime.jsx('Text', { style: [{ color: '#fff' }, false], children: 'Games' });
  const tab = t.quiet(() => M.jsxRuntime.jsx('View', { name: 'space-switcher-game', focusable: true, children: text }));
  assert.ok(Array.isArray(tab.props.children), 'tab children');
  assert.strictEqual(tab.props.children[0].key, 'ak-tab-icon');
  /* a tinted copy of the system icon's picture (IconPS draws its own grey) */
  assert.strictEqual(tab.props.children[0].props.children.props.source.uri, 'cxml://icon/game', 'system icon');
  assert.strictEqual(tab.props.children[1].key, 'ak-tab-text');
  const group = t.quiet(() => M.jsxRuntime.jsx('FocusLayerPS', { name: 'space-switcher', children: [tab] }));
  const keys = group.props.children.map((k) => k.key);
  assert.deepStrictEqual(keys.filter((k) => /^ak-group/.test(k)), ['ak-group-bg', 'ak-group-left', 'ak-group-right']);
  keysOk(group.props.children.filter((k) => k !== tab), 'group');
  /* the inner pass (same props) does not add them twice */
  const again = t.quiet(() => M.jsxRuntime.jsx('View', { name: 'space-switcher', children: group.props.children }));
  assert.strictEqual(again.props.children.length, group.props.children.length);
  assert.strictEqual(t.T.errors, 0);
  console.log('ok: tab icons and the tabs group');
}

// ---- 4b. r3: custom tabs get their slot's icon; the group fits beside the bar's buttons ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK, { tabsIconsOn: true, tabsGroup: true, aniketos_tabsCustom2Icon: 'star',
                                            powerBtnOn: true, tabsGroupPadding: 16 }), EMPTY,
                 { config: { tabs: [{ id: 'aniketos-k1', caption: 'Karta 1', label: 'Karta 1', limit: 7780, slot: 0 },
                                    { id: 'aniketos-k2', caption: 'Karta 2', label: 'Karta 2', limit: 7781, slot: 1 }] } });
  start(t, M);
  const text = (s) => M.jsxRuntime.jsx('Text', { style: [{ color: '#fff' }, { opacity: 0.6 }], children: s });
  const k1 = t.quiet(() => M.jsxRuntime.jsx('View', { name: 'space-switcher-aniketos-k1', focusable: true, children: text('Karta 1') }));
  assert.strictEqual(k1.props.children.props.children, 'Karta 1', 'no icon in slot 1: the text stays');
  const k2 = t.quiet(() => M.jsxRuntime.jsx('View', { name: 'space-switcher-aniketos-k2', focusable: true, children: text('Karta 2') }));
  assert.strictEqual(k2.props.children[0].key, 'ak-tab-icon', 'slot 2 icon');
  assert.strictEqual(k2.props.children[0].props.children.props.source.uri, 'cxml://icon/star');
  const old = t.quiet(() => M.jsxRuntime.jsx('View', { name: 'space-switcher-ak_fav', focusable: true, children: text('Fav') }));
  assert.ok(!Array.isArray(old.props.children), 'no icon slot for a tab the console does not have');
  /* the power button measured at x=894 (the r2 overlap), the group at 84..971 */
  const Button = function Button(p) { return M.React.createElement('View', p); };
  const Search = function Search() { return M.React.createElement(Button, { testID: 'system-search', iconId: 'search' }); };
  const icons = { Search: Search, Settings: function () {}, Profile: function () {} };
  t.feed({ OptionsMenuPS: function OptionsMenuPS() {}, MenuListItemPS: { Button: function MenuButton() {} } }, 14);
  t.feed(icons, 11);
  t.quiet(() => M.jsxRuntime.jsx(Button, { testID: 'system-search', iconId: 'search' }));
  let root = icons.Search({});  /* with our HEN button: Search + ours around the theme's */
  if (root.props.children[0].type.displayName === 'AniketosBarExtras') root = root.props.children[0].type({});
  const extras = root.props.children[0];
  const all = [];
  walk(t.quiet(() => extras.type(extras.props)), (e) => all.push(e));
  const place = all.find((e) => e.key === 'ak-bar-power');
  place.props.ref({ measureInWindow: (cb) => cb(894, 35, 104, 56) });
  t.quiet(() => place.props.onLayout());
  const group = t.quiet(() => M.jsxRuntime.jsx('FocusLayerPS', { name: 'space-switcher', children: [k2] }));
  const native = [];
  group.props.ref({ measureInWindow: (cb) => cb(84, 27, 887, 72), setNativeProps: (p) => native.push(p) });
  t.quiet(() => group.props.onLayout({ nativeEvent: { layout: { x: 0, y: 27, width: 887, height: 72 } } }));
  const k = native.length && native[0].style.transform[1].scale;
  assert.ok(k > 0.5 && k < 1 && 84 + 887 * k <= 894 - 16, 'scaled to end before Power: ' + k);
  assert.ok(native[0].style.transform[0].translateX < 0, 'kept at its left edge');
  const again = t.quiet(() => M.jsxRuntime.jsx('FocusLayerPS', { name: 'space-switcher', children: [k2] }));
  assert.deepStrictEqual(again.props.style[again.props.style.length - 1].transform, native[0].style.transform,
                         'the next render keeps the fit');
  assert.ok(t.logs.some((l) => /tabs group: scale/.test(l)));
  assert.strictEqual(t.T.errors, 0);
  console.log('ok: custom tab icons by slot; tabs group fitted beside Power (scale ' + k + ')');
}

// ---- 4c. r4 (review r3 #2): a bar button below the group does not shrink it ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK, { tabsGroup: true, powerBtnOn: true }), EMPTY);
  start(t, M);
  const Button = function Button(p) { return M.React.createElement('View', p); };
  const Search = function Search() { return M.React.createElement(Button, { testID: 'system-search', iconId: 'search' }); };
  const icons = { Search: Search, Settings: function () {}, Profile: function () {} };
  t.feed({ OptionsMenuPS: function OptionsMenuPS() {}, MenuListItemPS: { Button: function MenuButton() {} } }, 14);
  t.feed(icons, 11);
  t.quiet(() => M.jsxRuntime.jsx(Button, { testID: 'system-search', iconId: 'search' }));
  let root = icons.Search({});
  if (root.props.children[0].type.displayName === 'AniketosBarExtras') root = root.props.children[0].type({});
  const extras = root.props.children[0];
  const all = [];
  walk(t.quiet(() => extras.type(extras.props)), (e) => all.push(e));
  const place = all.find((e) => e.key === 'ak-bar-power');
  /* measured under the group (a theme moved it there) */
  place.props.ref({ measureInWindow: (cb) => cb(500, 435, 104, 56) });
  t.quiet(() => place.props.onLayout());
  const group = t.quiet(() => M.jsxRuntime.jsx('FocusLayerPS', { name: 'space-switcher', children: [] }));
  const native = [];
  group.props.ref({ measureInWindow: (cb) => cb(84, 27, 887, 72), setNativeProps: (p) => native.push(p) });
  t.quiet(() => group.props.onLayout({ nativeEvent: { layout: { x: 0, y: 27, width: 887, height: 72 } } }));
  assert.strictEqual(native.length, 0, 'not scaled for a button below it');
  assert.strictEqual(t.T.errors, 0);
  console.log('ok: a bar button below the tabs group leaves it at full size');
}

// ---- 5. bar extras: power menu sends the event, trophies, controller ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK, { powerBtnOn: true, trophyBtnOn: true, padInfoOn: true }), EMPTY,
                 { config: { icon: '/x.png' } });
  start(t, M);
  const Button = function Button(p) { return M.React.createElement('View', p); };
  const Search = function Search(p) { return M.React.createElement(Button, { testID: 'system-search', iconId: 'search' }); };
  const icons = { Search: Search, Settings: function () {}, Profile: function () {} };
  const menuParts = { OptionsMenuPS: function OptionsMenuPS() {}, MenuListItemPS: { Button: function MenuButton() {} } };
  t.feed(menuParts, 14);
  t.feed({ useLink: () => () => {} }, 15);
  t.feed(icons, 11);
  assert.notStrictEqual(icons.Search, Search, 'Search wrapped');
  /* the bar button type is seen on Search's element */
  t.quiet(() => M.jsxRuntime.jsx(Button, { testID: 'system-search', iconId: 'search' }));
  /* our HEN button still made from the bar's own Search */
  const both = t.quiet(() => icons.Search({}));
  assert.strictEqual(both.type, M.React.Fragment, 'HEN: Search + our button');
  const shownSearch = both.props.children[0];
  assert.strictEqual(shownSearch.type.displayName, 'AniketosBarExtras', 'the theme Search is drawn');
  const inner = shownSearch.type({});
  const extras = inner.props.children[0];
  const out = t.quiet(() => extras.type(extras.props));
  keysOk(out, 'bar buttons');
  const allEls = [];
  walk(out, (e) => allEls.push(e));
  const power = allEls.find((e) => e.props && e.props.testID === 'ak-power');
  const trophy = allEls.find((e) => e.props && e.props.testID === 'ak-trophy');
  assert.ok(power && trophy, 'power and trophies buttons');
  const items = allEls.find((e) => e.type === menuParts.OptionsMenuPS).props.contextItems;
  assert.deepStrictEqual(items.map((i) => i.key), ['ak-power-rest', 'ak-power-restart', 'ak-power-off']);
  t.quiet(() => items[1].props.onPress());
  assert.ok(t.logs.includes('ANIKETOS:theme|power|restart'), 'power press sends the event');
  assert.ok(allEls.some((e) => e.key === 'ak-bar-pad'), 'controller');
  /* the battery parser (Zhi's padFind) */
  const f = t.T.padFind({ results: [{ type: 'controller', battery: { level: 7, charging: false } }] }, 0, {});
  assert.strictEqual(t.T.padPercent(f), 70);
  assert.strictEqual(t.T.batteryIcon({ pct: 70, charging: false }), 'battery_full');
  assert.strictEqual(t.T.errors, 0, t.logs.filter((l) => /error/.test(l)).join(' | '));
  console.log('ok: bar buttons (power event, trophies, controller), HEN button kept');
}

// ---- 6. the profile moved off the bar: its own layer and keys ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK, { profileX: -600, profileY: 700 }), EMPTY);
  start(t, M);
  t.feed({ FocusLayerPS: function FocusLayerPS() {} }, 16);
  const Profile = function Profile() {};
  const icons = { Search: function () {}, Settings: function () {}, Profile: Profile };
  t.feed(icons, 11);
  assert.strictEqual(icons.Profile.__aniketosThemeOrig, Profile, 'profile left the bar');
  /* the home module does not move the bar copy as well */
  const bar = t.quiet(() => M.jsxRuntime.jsx('View', { testID: 'system-profile', style: 1 }));
  assert.ok(!Array.isArray(bar.props.style), 'no second move');
  const root = t.quiet(() => M.jsxRuntime.jsx('View', { style: t.T.roots[0], children: 'x' }));
  const layer = root.props.children[1];
  const moved = layer.props.children.find((e) => e.key === 'ak-moved-icons');
  const view = moved.props.children[0];
  assert.strictEqual(view.key, 'ak-icon-profile');
  assert.strictEqual(view.props.style.left, 1566 - 600);
  assert.strictEqual(view.props.style.top, 735);
  assert.strictEqual(typeof view.props.onUpKeyDown, 'function', 'keys');
  assert.strictEqual(view.props.children.props.name, 'ak-icon-profile', 'own focus layer');
  /* the row goes down to it */
  const row = t.quiet(() => M.jsxRuntime.jsx('Row', { LazyTileOptionsMenu: 1, onDownKeyDown: () => true }));
  assert.ok(row.props.onDownKeyDown.__akTheme, 'row down to the icon');
  assert.strictEqual(t.T.errors, 0);
  console.log('ok: moved profile in its own focus layer with keys');
}

// ---- 6b. a detached Search with iconsNav off: drawn at its place, no keys ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK, { searchDetached: true, iconsNav: false }), EMPTY);
  start(t, M);
  const icons = { Search: function Search() {}, Settings: function () {}, Profile: function () {} };
  t.feed(icons, 11);
  const root = t.quiet(() => M.jsxRuntime.jsx('View', { style: t.T.roots[0], children: 'x' }));
  const moved = root.props.children[1].props.children.find((e) => e.key === 'ak-moved-icons');
  const view = moved.props.children[0];
  assert.strictEqual(view.key, 'ak-icon-search');
  assert.deepStrictEqual([view.props.style.left, view.props.style.top], [1500, 960]);
  assert.strictEqual(view.props.onUpKeyDown, undefined, 'no keys of ours');
  console.log('ok: detached Search with iconsNav off');
}

// ---- 7. a component that throws draws the original; 5 throws switch it off ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK), EMPTY);
  start(t, M);
  let n = 0;
  const C = t.T.component('Bad', () => { n++; throw new Error('boom'); }, []);
  for (let i = 0; i < 7; i++) assert.strictEqual(t.quiet(() => C({ fallback: 'orig' })), 'orig');
  assert.strictEqual(n, 5, 'off after 5 throws');
  assert.ok(t.T.off['component Bad']);
  console.log('ok: a throwing component draws the original');
}

// ---- 7b. a component with a bundle hook keeps its hook count once switched off ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK), EMPTY);
  start(t, M);
  let hooks = 0;
  const count = (f) => function () { hooks++; return f.apply(this, arguments); };
  M.React.useState = count(M.React.useState);
  M.React.useEffect = count(M.React.useEffect);
  const useLink = count(() => () => {});
  const C = t.T.component('Hooked', () => { throw new Error('boom'); }, [], () => useLink('x'));
  const per = [];
  for (let i = 0; i < 7; i++) {
    hooks = 0;
    assert.strictEqual(t.quiet(() => C({ fallback: 'orig' })), 'orig');
    per.push(hooks);
  }
  assert.ok(t.T.off['component Hooked'], 'switched off');
  assert.deepStrictEqual(per, [3, 3, 3, 3, 3, 3, 3], 'same hooks on every render');
  console.log('ok: a switched-off component calls the same hooks');
}

// ---- 7c. no folders yet: the Options menu still tells a Media app's space ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK), EMPTY);
  start(t, M);
  const media = [rec('PPSA00009'), rec('NPXS40139')];
  const acc = { getItems: () => Promise.resolve({ items: media.slice() }) };
  t.feed({ AppBrowseItemAccessor: acc }, 10);
  const menuMod = { fetchExperienceOptionsByTitleId: () => Promise.resolve([{ id: 'MENU_ID_APPLICATION_DELETE' }]) };
  t.feed(menuMod, 12);
  pending.push(acc.getItems(1).then(() => menuMod.fetchExperienceOptionsByTitleId('PPSA00009')).then((items) => {
    assert.strictEqual(items[0].id, 'MENU_ID_APPLICATION_DELETE', 'the menu as the Home gave it');
    assert.ok(t.logs.some((l) => l === 'ANIKETOS:theme|folder|game=PPSA00009 space=media in=-'), 'media space');
    console.log('ok: no folders yet: the Options menu sends the Media space');
  }));
}

// ---- 8. 5.50-like: no JSX runtime ----
{
  for (const v of [Object.assign({}, STOCK), Object.assign({}, STOCK, { tabsIconsOn: true, profileY: 700 })]) {
    const M = mocks();
    const t = boot(v, Object.assign({}, EMPTY, { folders: [{ name: 'F', space: 'game', pos: 0, icon: '',
                                                            color: '', alpha: null, titles: ['PPSA00001'] }] }));
    start(t, M, false);
    t.quiet(() => M.rn.AppRegistry.runApplication('home', {}));
    assert.ok(M.React.createElement.__aniketosTheme, '5.50: createElement wrapped (folders)');
    const el = M.React.createElement('View', { testID: 'x' }, 'a');
    assert.ok(el && el.props.children === 'a');
    const root = t.quiet(() => M.React.createElement('View', { style: t.T.roots[0] }, 'x'));
    assert.strictEqual(root.props.children[1].key, 'ak-theme-front');
    assert.strictEqual(t.T.errors, 0, '5.50: no errors');
  }
  console.log('ok: 5.50-like feed (createElement path) without errors');
}

Promise.all(pending).then(() => {
  console.log('ok: round-2 Home theme modules');
  process.exit(0);
}, (e) => {
  console.error(e);
  process.exit(1);
});
