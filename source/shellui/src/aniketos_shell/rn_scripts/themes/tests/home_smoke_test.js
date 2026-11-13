// Smoke test of the theme runtime and the Home theme module (themes contract
// 4.5), with mock React / react-native / JSX runtime and a fake module feed,
// evaluated in the injector's order: prelude stand-in, theme config, theme
// runtime, Home theme module, our Home config, our Home script.
// usage: node home_smoke_test.js [path/to/5.50/home.js]
// The 5.50 part runs only when the decrypted 5.50 Home bundle is given
// (.docker/re/fw550/bundles/home.js, read only).
'use strict';
const fs = require('fs'), path = require('path'), assert = require('assert');

const HERE = __dirname;
const pending = [];
function source(file) {
  const s = fs.readFileSync(file, 'utf8');
  for (let i = 0; i < s.length; i++)
    assert.ok(s.charCodeAt(i) < 0x7f, file + ': byte ' + i + ' is not ASCII');
  assert.strictEqual(s.split(')JS"').length, 2, file + ': one )JS" delimiter');
  return s.slice(s.indexOf('R"JS(') + 5, s.lastIndexOf(')JS"'));
}
const RUNTIME = source(path.join(HERE, '..', 'theme_runtime_js.inc'));
// the Home modules as ThemeScripts::Home() joins them (theme_home_scripts.cpp)
const HOME = ['theme_home_js.inc', 'theme_tiles_js.inc', 'theme_folders_js.inc', 'theme_bar_js.inc']
  .map((f) => source(path.join(HERE, '..', f))).join('\n');
const OURS = source(path.join(HERE, '..', '..', 'home_inject_js.inc'));

// stock values as the native side sends them (the PS5 look)
const STOCK = {
  tileSize: 106, focusSize: 168, tileCorners: 16, rowOffsetY: 0, focusX: 0, focusY: 0,
  fixDetails: true, hubOffset: 0, rowSpeed: 1, rowMaxGames: 12, rowX: 0, rowGapAfter: 0,
  rowGapBefore: 0, rowTileGap: 8, animationSpeed: 1, tileEdgeFade: false, tileEdgeFadeLeft: 250,
  tileEdgeFadeRight: 450, tileEdgeFadeInset: 0, tileEdgeFadeMin: 0, tileEdgeFadeFocused: false,
  tabsAlign: '', tabsWidth: 1752, tabsX: 0, tabsY: 0, tabsSpacing: 64, tabsFontSize: 0,
  tabsInactiveOpacity: 0.6, tabsSameWeight: false, tabsColor: '', tabsFontStyle: '',
  tabsPillOn: false, tabsPillColor: '#ffffff', tabsPillOpacity: 0.18, tabsPillCorners: 30,
  tabsPillPadX: 24, tabsPillPadY: 6, tabsPillBorderColor: '#ffffff', tabsPillBorderWidth: 0,
  tabsPillTextColor: '', tabRecentOn: false, tabRecentName: 'Recently played', tabRecentMax: 12,
  tabFavOn: false, tabFavName: 'Favourites', tabFavFirst: true, tabNeverOn: false,
  tabNeverName: 'Never played', favMenu: true, tileNameX: 0, tileNameY: 0, tileNameScale: 1,
  tileNameColor: '', tileNameFontStyle: '', hidePS5Icon: false, iconsX: 0, iconsY: 0,
  iconSize: 0, searchX: 0, searchY: 0, settingsX: 0, settingsY: 0, profileX: 0, profileY: 0,
  searchScale: 1, settingsScale: 1, profileScale: 1, hideIconLabels: false, clockGap: 0,
  clockX: 0, clockY: 0, clockFontSize: 0, clockColor: '', clockFontStyle: '', ownClock: false,
  ownClockX: 1560, ownClockY: 30, ownClockWidth: 280, ownClockAlign: 'right',
  ownClockFontStyle: '', hideStore: false, hideAllApps: false, hideGallery: false,
  hideTileName: false, hideTabs: false, hideSearch: false, hideSettings: false,
  hideProfile: false, hideClock: false, hideTiles: '', fontStyle: '', textShadow: 0,
  textShadowColor: '#000000', textShadowOpacity: 0.7
};

const EL = Symbol.for('react.element'), MEMO = Symbol.for('react.memo');
function mocks() {
  const React = {
    createElement(type, props, ...kids) {
      const p = Object.assign({}, props);
      if (kids.length) p.children = kids.length === 1 ? kids[0] : kids;
      return { $$typeof: EL, type, props: p };
    },
    isValidElement: (e) => !!e && e.$$typeof === EL,
    memo: (type) => ({ $$typeof: MEMO, type, compare: null }),
    Fragment: Symbol.for('react.fragment'), Component: function () {},
    useState: (v) => [v, () => {}], useEffect: () => {}, useRef: (v) => ({ current: v }),
    useMemo: (f) => f(), useCallback: (f) => f, useContext: () => ({}),
  };
  const jsxRuntime = {
    Fragment: React.Fragment,
    jsx: (type, props) => ({ $$typeof: EL, type, props }),
    jsxs: (type, props) => ({ $$typeof: EL, type, props }),
  };
  const rn = {
    AppRegistry: { runs: 0, runApplication() { this.runs++; }, registerComponent() {} },
    StyleSheet: { create: (o) => o },
    FontSizePS: { SizeXSmall: 18, SizeSmall: 21, SizeNormal: 24, SizeLarge: 27, SizeXLarge: 30,
                  Size5XLarge: 120 },
    View: 'View', Text: 'Text', NativeModules: {}, AppState: { currentState: 'active', addEventListener() {} },
    Animated: {
      spring: (v, c) => ({ spring: c }), timing: (v, c) => ({ timing: c }),
      add: (a, b) => ({ interpolate: (cfg) => ({ added: [a, b], cfg }) }),
    },
  };
  return { React, jsxRuntime, rn };
}

// one fresh "app": globals, the scripts in order, a feed of modules
function boot(values, opts) {
  opts = opts || {};
  for (const k of ['__aniketosThemeRT', '__aniketosTheme', '__aniketos', '__aniketosConfig',
                   '__aniketosModules', '__aniketosDiag'])
    delete globalThis[k];
  const listeners = [], diags = [], logs = [];
  globalThis.__aniketosModules = (cb, diag) => { listeners.push(cb); if (diag) diag('module system', true); };
  globalThis.__aniketosModules.describe = () => 'test';
  globalThis.__aniketosDiag = (c) => { const d = (w, ok, det) => diags.push([c, w, ok, det]); d.summary = () => {}; return d; };
  const realLog = console.log;
  console.log = (m) => { logs.push(String(m)); };
  try {
    globalThis.__aniketosTheme = { app: 'home', name: 'Test', values: values, debug: false };
    (0, eval)(RUNTIME);
    if (opts.extra) opts.extra(globalThis.__aniketosThemeRT);
    (0, eval)(HOME);
    globalThis.__aniketosConfig = Object.assign({
      app: 'home', tabs: [], icon: '', glyph: '', presence: '', clock: null,
      stockCaptions: {}, tileRounding: -1, webTiles: { rev: 1, tiles: [{ id: 'AKWB00001', name: 'Web', url: 'https://x' }] },
      gameIcons: {}, theme: true
    }, opts.config || {});
    (0, eval)(OURS);
  } finally { console.log = realLog; }
  const feed = (exports, id) => {
    const m = { exports };
    const realLog2 = console.log;
    console.log = (x) => { logs.push(String(x)); };
    try { for (const l of listeners) l(m, id); } finally { console.log = realLog2; }
    return m;
  };
  return { T: globalThis.__aniketosThemeRT, A: globalThis.__aniketos, feed, diags, logs, listeners };
}
function quiet(fn) {
  const realLog = console.log, out = [];
  console.log = (m) => out.push(String(m));
  try { return fn(); } finally { console.log = realLog; }
}

// the sheets as the bundle makes them (11.40 shapes, from the Hermes dump)
function sheets() {
  return {
    constants: { EXPERIENCE_SIZE: 106, SCALED_EXP_SIZE: 168, EXPERIENCE_SCALE: 168 / 106,
                 SCALED_EXP_MARGIN_LEFT: 172, MINIMIZED_EXP_MARGIN_TOP: 48, MINIMIZED_EXP_MARGIN_LEFT: 48,
                 MINIMIZED_EXP_SIZE: 80, MINIMIZED_EXP_SCALE: 80 / 168, VERTICAL_HEIGHT_CHANGE: 40,
                 BORDER_RADIUS: 16 },
    tabs: { spaceSwitcher: { flexDirection: 'row' }, spaceSwitcherItem: { marginRight: 64, padding: 8 },
            spaceSwitcherItemBlur: { fontWeight: 'normal', opacity: 0.6 },
            spaceSwitcherItemText: { fontWeight: 'bold', fontSize: 27 } },
    clock: { clockWrapper: { marginLeft: 88 }, clock: { fontSize: 27, textAlign: 'right' } },
    bar: { container: { flexDirection: 'column-reverse' }, spaceSwitcherWrapper: { height: 126, marginLeft: 84 },
           systemWrapper: { flex: 1, height: 126, marginRight: 84 } },
    icons: { iconContainer: { width: 56 }, iconImage: { height: 56 }, iconTextContainer: { top: 56 },
             iconText: { fontSize: 18 } },
    title: { experienceTitleContainer: { position: 'absolute', left: 356, top: 106 },
             itemContainer: { position: 'absolute' }, tagText: { color: 'rgba(255,255,255,0.7)' } },
    row: { experienceTitle: { fontSize: 24 }, focusContainer: { borderRadius: 168 / 106 * 16 },
           strandContainer: { width: 1500, height: 168 }, strandStyle: { marginLeft: 172 },
           container: { height: 168 }, optionsMenuStyle: { height: 106, width: 106 } },
    wrap: { experienceSwitcherWrapper: { height: 168 }, spaceSwitcherWrapper: { height: 126 } },
  };
}
function runApp(t, M) {
  t.feed(M.React, 1);
  t.feed(M.rn, 2);
  t.feed(M.jsxRuntime, 3);
  const s = sheets(), made = {};
  quiet(() => { for (const k in s) made[k] = M.rn.StyleSheet.create(s[k]); });
  t.feed(made.constants, 10);
  t.feed({ SYSTEM_ICON_SIZE: 56, SYSTEM_ICON_SIZE_NO_GLANCE: 48 }, 11);
  M.rn.AppRegistry.runApplication('home', {});
  return made;
}

// ---- 1. stock values: nothing changes, nothing throws ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK));
  const made = runApp(t, M);
  assert.deepStrictEqual(made.constants, sheets().constants, 'constants untouched');
  assert.deepStrictEqual(made.tabs, sheets().tabs, 'tab styles untouched');
  assert.deepStrictEqual(made.clock, sheets().clock, 'clock styles untouched');
  assert.deepStrictEqual(made.bar, sheets().bar, 'top bar untouched');
  assert.deepStrictEqual(made.title, sheets().title, 'tile name untouched');
  assert.deepStrictEqual(made.row, sheets().row, 'row untouched');
  const props = { testID: 'system-search', style: made.icons.iconContainer };
  /* round 4: the element hook is always on, a stock icon is only measured */
  const measured = M.jsxRuntime.jsx(M.rn.View, props).props;
  assert.ok(measured.style === props.style && typeof measured.ref === 'function' &&
            Object.keys(measured).length === 4, 'icon element only measured');
  const text = { style: [made.tabs.spaceSwitcherItemText, false], children: 'Games' };
  assert.strictEqual(M.jsxRuntime.jsx(M.rn.Text, text).props, text, 'tab text untouched');
  assert.strictEqual(t.T.errors, 0, 'no errors with stock values');
  assert.ok(M.jsxRuntime.jsx.__aniketosTheme, 'stock theme: jsx wrapped (round 4: boxes and row)');
  assert.strictEqual(typeof t.A.isHostTile, 'function', 'isHostTile exposed');
  assert.ok(t.A.isHostTile('AKWB00001') && !t.A.isHostTile('PPSA00001'));
}

// ---- 2. a non-stock theme changes the expected keys ----
{
  const M = mocks();
  const v = Object.assign({}, STOCK, {
    tileSize: 150, focusSize: 238, tileCorners: 22, rowOffsetY: 130, tabsColor: '#2fd0e6',
    tabsSpacing: 40, tabsFontSize: 28, tabsSameWeight: true, tabsPillOn: true,
    tabsPillTextColor: '#000000', tabsPillOpacity: 0.5, clockColor: '#ff0000', clockFontSize: 31,
    iconsX: 10, searchX: -20, searchScale: 1.5, hideSettings: true, hideTabs: false,
    hideStore: true, hideTiles: 'AKWB00001, CUSA00001', tileNameColor: '#ffff00',
    rowMaxGames: 3, rowSpeed: 2, iconSize: 64, hideIconLabels: true, hidePS5Icon: true,
    tabsAlign: 'center', rowTileGap: 20, fontStyle: 'italic'
  });
  const t = boot(v);
  const made = runApp(t, M);
  const c = made.constants;
  assert.strictEqual(c.EXPERIENCE_SIZE, 150);
  assert.strictEqual(c.SCALED_EXP_SIZE, 238);
  assert.strictEqual(c.BORDER_RADIUS, 22);
  assert.strictEqual(c.MINIMIZED_EXP_MARGIN_TOP, 48 - 130);
  assert.strictEqual(c.VERTICAL_HEIGHT_CHANGE, 40 + 130 + 70 + (238 - 150) - 62);
  assert.strictEqual(made.tabs.spaceSwitcherItemText.color, '#2fd0e6');
  assert.strictEqual(made.tabs.spaceSwitcherItem.marginRight, 40);
  assert.strictEqual(made.tabs.spaceSwitcherItemBlur.fontWeight, 'bold', 'same weight');
  const sizes = [18, 21, 24, 27, 30];
  assert.ok(sizes.includes(made.tabs.spaceSwitcherItemText.fontSize), 'tab size from the table');
  assert.ok(sizes.includes(made.clock.clock.fontSize), 'clock size from the table');
  assert.strictEqual(made.clock.clock.color, '#ff0000');
  assert.strictEqual(made.bar.systemWrapper.marginRight, 74);
  assert.strictEqual(made.bar.spaceSwitcherWrapper.position, 'absolute');
  assert.strictEqual(made.icons.iconText.color, 'transparent');
  assert.strictEqual(made.title.tagText.color, '#ffff00');
  assert.strictEqual(made.row.focusContainer.borderRadius, 22 * 238 / 150);
  // icons: moved / hidden, our HEN button never hidden
  const icon = M.jsxRuntime.jsx(M.rn.View, { testID: 'system-search', style: made.icons.iconContainer });
  assert.deepStrictEqual(icon.props.style[1], { left: -20, transform: [{ scale: 1.5 }] });
  assert.strictEqual(M.jsxRuntime.jsx(M.rn.View, { testID: 'system-settings', style: 1 }), null, 'T.HIDE draws nothing');
  assert.ok(M.jsxRuntime.jsx(M.rn.View, { testID: 'aniketos-hen', style: 1 }), 'our button stays');
  assert.strictEqual(M.jsxRuntime.jsx('View', { testID: 'platformIcon-PS5' }), null);
  // tabs: pill on the selected tab's own View, its text colour
  const sel = M.jsxRuntime.jsx(M.rn.Text, { style: [made.tabs.spaceSwitcherItemText, false], children: 'Games' });
  assert.strictEqual(sel.props.style[2].color, '#000000');
  assert.strictEqual(sel.props.style[2].fontStyle, 'italic');
  const tab = M.jsxRuntime.jsx(M.rn.View, { name: 'space-switcher-game', focusable: true, style: made.tabs.spaceSwitcherItem, children: sel });
  assert.strictEqual(tab.props.style[1].backgroundColor, 'rgba(255, 255, 255, 0.5)');
  const other = M.jsxRuntime.jsx(M.rn.View, { name: 'space-switcher-media', focusable: true, style: 1,
    children: { props: { style: [made.tabs.spaceSwitcherItemText, made.tabs.spaceSwitcherItemBlur] } } });
  assert.strictEqual(other.props.style[1].backgroundColor, undefined);
  const layer = M.jsxRuntime.jsx('FocusLayer', { name: 'space-switcher', style: 1 });
  assert.strictEqual(layer.props.style[1].alignSelf, 'center');
  const strand = M.jsxRuntime.jsx('Strand', { itemMargin: 8, selectedItem: 'x', keyExtractor: () => '' });
  assert.strictEqual(strand.props.itemMargin, 20);
  // row filters: Store and hideTiles out, our web tile spared
  const atoms = { useAtomValue: (a) => a, atomFamily: () => {} };
  t.feed(atoms, 20);
  const list = [{ id: 'NPXS40047' }, { id: 'AKWB00001' }, { id: 'CUSA00001' }, { id: 'PPSA00002' }];
  const kept = atoms.useAtomValue(list);
  assert.deepStrictEqual(kept.map((e) => e.id), ['AKWB00001', 'PPSA00002']);
  assert.strictEqual(atoms.useAtomValue(list), kept, 'one copy per list');
  // rowMaxGames on the Games row of the titles store
  const store = { spaceIds: ['game', 'media'], default: { fetchTitleByUserId: () => Promise.resolve([
    { items: ['A', 'B', 'C', 'D', 'E'].map((x) => ({ titleId: 'PPSA0000' + x.charCodeAt(0) % 10 })).concat([{ titleId: 'NPXS40071' }]) },
    { items: [{ titleId: 'CUSA00009' }] }]), addListener() {} } };
  t.feed(store, 21);
  // animations
  const spun = M.rn.Animated.spring({}, { stiffness: 256, damping: 21, mass: 0.1 });
  assert.strictEqual(spun.spring.stiffness, 256 * 4);
  // icon size constants
  // the module with SYSTEM_ICON_SIZE was fed in runApp
  assert.strictEqual(t.T.errors, 0, 'no errors: ' + t.logs.filter((l) => /error/.test(l)).join(' | '));
  pending.push(store.default.fetchTitleByUserId(1, 12).then((rows) => {
    assert.deepStrictEqual(rows[0].items.map((r) => r.titleId).length, 4, '3 games + Game Library');
    console.log('ok: rowMaxGames keeps 3 games and the Game Library');
  }));
}

// ---- 3. fontSize never returns a raw size ----
{
  const t = boot(Object.assign({}, STOCK));
  assert.strictEqual(t.T.fontSize(28), 0, 'no table yet: 0, the caller leaves fontSize unset');
  const M = mocks();
  runApp(t, M);
  for (let px = 1; px < 200; px++) assert.ok([18, 21, 24, 27, 30].includes(t.T.fontSize(px)), 'size ' + px);
  assert.strictEqual(t.T.fontSize(0), 0);
}

// ---- 4. a throwing hook is switched off after 5 throws ----
{
  const M = mocks();
  let calls = 0;
  const t = boot(Object.assign({}, STOCK), { extra: (T) => T.register({ name: 'bad', apps: ['home'],
    element() { calls++; throw new Error('boom'); } }) });
  runApp(t, M);
  for (let i = 0; i < 8; i++) {
    const el = quiet(() => M.jsxRuntime.jsx('View', { a: i }));
    assert.strictEqual(el.props.a, i, 'original props used after a throw');
  }
  assert.strictEqual(calls, 5, 'switched off after 5 throws');
  assert.ok(t.T.off.bad, 'module bad is off');
  assert.ok(t.T.errors >= 5);
}

// ---- 5. a theme never adds tabs: the bar is Games, Media and our custom tabs ----
{
  const M = mocks();
  // Zhi's extra tabs switched on in the theme: ShellUI never sends them (fields.def),
  // and a stale config with them gives no tab either
  const t = boot(Object.assign({}, STOCK, { tabRecentOn: true, tabFavOn: true, tabNeverOn: true }), { config: {
    tabs: [{ id: 'aniketos-k1', caption: 'Karta 1', label: 'Karta 1', limit: 7780, slot: 0 },
           { id: 'aniketos-k2', caption: 'Karta 2', label: 'Karta 2', limit: 7781, slot: 1 }] } });
  runApp(t, M);
  const seen = [];
  const accessor = { setSearchCondition: (ctx, c) => seen.push(c) };
  const spaces = { spaceIds: ['game', 'media'], textBySpaceId: { game: 'G', media: 'M' }, AppBrowseItemAccessor: accessor };
  quiet(() => t.feed(spaces, 30));
  assert.deepStrictEqual(spaces.spaceIds, ['game', 'media', 'aniketos-k1', 'aniketos-k2'], 'only the console tabs, in order');
  accessor.setSearchCondition(1, { contentLimit: 12, filterTypeDispLocationSpace: 'aniketos-k2' });
  assert.strictEqual(seen[0].filterTypeDispLocationSpace, 'game');
  assert.strictEqual(seen[0].contentLimit, 7781, 'our tab keeps its own marker');
  console.log('ok: a theme adds no tabs; Games, Media, Karta 1, Karta 2');
}

// ---- 6. no JSX runtime (5.50): createElement wrapped at runApplication ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK, { hideSearch: true }));
  t.feed(M.React, 1);
  t.feed(M.rn, 2);
  M.rn.AppRegistry.runApplication('home', {});
  assert.ok(M.React.createElement.__aniketosTheme, 'createElement wrapped');
  assert.strictEqual(M.React.createElement('View', { testID: 'system-search' }), null);
  assert.ok(M.React.createElement('View', { testID: 'x' }), 'others drawn');
}

// ---- 6b. own clock: our dressed stock clock moved into its box ----
{
  const M = mocks();
  const t = boot(Object.assign({}, STOCK, { ownClock: true, ownClockX: 1500, ownClockY: 40,
                                            ownClockWidth: 300, ownClockAlign: 'right', hideClock: true }));
  const made = runApp(t, M);
  assert.notStrictEqual(made.clock.clockWrapper.display, 'none', 'own clock wins over hideClock');
  assert.strictEqual(made.clock.clock.textAlign, 'right');
  const first = M.jsxRuntime.jsx(M.rn.View, { style: made.clock.clockWrapper, children: 'x' });
  assert.strictEqual(typeof first.props.onLayout, 'function');
  assert.strictEqual(first.props.style, made.clock.clockWrapper, 'no move before a measurement');
  first.props.ref({ measureInWindow: (cb) => cb(1700, 50) });
  first.props.onLayout({ nativeEvent: { layout: { x: 600, y: 20, width: 80, height: 30 } } });
  pending.push(new Promise((ok) => setTimeout(ok, 1700)).then(() => {
    /* (redrawClock is looked up on globalThis.__aniketos at call time; later
       parts of this test made a new one, so it is not counted here) */
    const moved = M.jsxRuntime.jsx(M.rn.View, { style: made.clock.clockWrapper, children: 'x' });
    assert.deepStrictEqual(moved.props.style[1], { transform: [{ translateX: 20 }, { translateY: -10 }] });
    /* a wider text (10:00) stays right-aligned in the box */
    moved.props.onLayout({ nativeEvent: { layout: { x: 590, y: 20, width: 90, height: 30 } } });
    const wider = M.jsxRuntime.jsx(M.rn.View, { style: made.clock.clockWrapper, children: 'x' });
    assert.deepStrictEqual(wider.props.style[1].transform[0], { translateX: 20 });
    console.log('ok: own clock moved to its box (measured slot, right aligned)');
  }));
}

// ---- 7. the real 5.50 Home modules, stock theme and a changed one ----
const bundle = process.argv[2];
if (bundle && fs.existsSync(bundle)) {
  const src = fs.readFileSync(bundle, 'utf8').split('\n');
  function run550(values) {
    const M = mocks();
    const RN = Object.assign(M.rn, { I18nPS: { t: (k) => k, tByValue: (k) => k }, Button: 'Button',
                                     FocusLayerPS: 'FocusLayerPS', SystemSoundPS: { playByID() {} } });
    const defs = {}, cache = {};
    globalThis.__haul_application = { l(id, fn) { defs[id] = fn; } };
    const load = (id) => { const line = src.find((l) => l.startsWith('/*@module ' + id + '*/')); (0, eval)(line.slice(line.indexOf('*/') + 2)); };
    function any() {
      const f = function () { return any(); };
      return new Proxy(f, { get: (tg, k) => (k === '__esModule' ? true : k === Symbol.toPrimitive ? () => 0 : any()),
                            construct: () => any() });
    }
    const t = boot(values);
    function req(id) {
      if (id === 0) return (m) => (m && m.__esModule ? m : { default: m });
      if (id === 2) return Object.assign({ default: M.React, __esModule: true }, M.React);
      if (id === 1) return RN;
      if (id === 6) return { useAtomValue: () => 'game', atomFamily() {} };
      if (id === 8) return { __esModule: true, default: Object.assign };
      if (cache[id]) return cache[id].exports;
      if (!defs[id]) return any();
      const m = (cache[id] = { exports: {} });
      defs[id](m, m.exports, req);
      quiet(() => t.feed(m.exports, id));
      return m.exports;
    }
    t.feed(M.React, 2);
    t.feed(RN, 1);
    const ids = [23, 849, 96, 226, 101, 102, 48, 59, 848, 847];
    for (const id of ids) load(id);
    quiet(() => { for (const id of ids) req(id); });
    quiet(() => RN.AppRegistry.runApplication('home', {}));
    return { t, M, req };
  }
  const stock = run550(Object.assign({}, STOCK));
  assert.strictEqual(stock.req(23).EXPERIENCE_SIZE, 106);
  assert.strictEqual(stock.req(849).default.spaceSwitcherItem.marginRight, 64);
  assert.strictEqual(stock.req(96).default.clockWrapper.marginLeft, 88);
  assert.strictEqual(stock.t.T.errors, 0, '5.50 stock: no errors');
  assert.ok(stock.M.React.createElement.__aniketosTheme, '5.50 stock: createElement wrapped (round 4)');
  const themed = run550(Object.assign({}, STOCK, { tileSize: 150, focusSize: 238, tabsSpacing: 40,
    tabsColor: '#2fd0e6', clockGap: 20, tileCorners: 22, tabsPillOn: true, tileNameX: 10 }));
  assert.strictEqual(themed.req(23).EXPERIENCE_SIZE, 150);
  assert.strictEqual(themed.req(23).BORDER_RADIUS, 22);
  assert.strictEqual(themed.req(849).default.spaceSwitcherItem.marginRight, 40);
  assert.strictEqual(themed.req(849).default.spaceSwitcherItemText.color, '#2fd0e6');
  assert.strictEqual(themed.req(96).default.clockWrapper.marginLeft, 108);
  assert.deepStrictEqual(themed.req(101).default.experienceTitleContainer.transform, [{ translateX: 10 }]);
  // the tab bar (module 847) drawn through the wrapped createElement: the pill on Games
  const Bar = themed.req(847).default;
  const bar = quiet(() => (Bar.type || Bar)({}));
  const tabs = [].concat(bar.props.children).flat();
  const game = tabs.find((e) => e && e.props && e.props.name === 'space-switcher-game');
  assert.ok(game && game.props.style[1].backgroundColor, '5.50 pill on the selected tab: ' + JSON.stringify(game && game.props.style));
  assert.ok(themed.M.React.createElement.__aniketosTheme, '5.50: createElement wrapped');
  assert.strictEqual(themed.t.T.errors, 0, '5.50 themed: no errors: ' + themed.t.logs.filter((l) => /error/.test(l)).join(' | '));
  console.log('ok: 5.50 Home modules (constants 23, tabs 849/847, clock 96, top bar 226, name 101): stock unchanged, theme applied, no errors');
} else {
  console.log('skip: 5.50 part (no bundle given)');
}
Promise.all(pending).then(() => {
  console.log('ok: theme runtime + Home module smoke test');
  process.exit(0); /* our Home script keeps timers of its own */
}, (e) => {
  console.error(e);
  process.exit(1);
});
