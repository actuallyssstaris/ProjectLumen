// Round-5 Home theme reports for the editor's identical Console look: Home
// measured without a theme (measure-only: no look, the other theme modules
// out), the focused tile and its neighbours from the carousel's slot boxes,
// the background from Home's own background cache (Cached.findBy), the tab
// glyphs, the |home fields, the one-a-second row and box reports.
// usage: node home_r5_test.js
'use strict';
const fs = require('fs'), path = require('path'), assert = require('assert');

const HERE = __dirname;
function source(file) {
  const s = fs.readFileSync(file, 'utf8');
  for (let i = 0; i < s.length; i++)
    assert.ok(s.charCodeAt(i) < 0x7f, file + ': byte ' + i + ' is not ASCII');
  return s.slice(s.indexOf('R"JS(') + 5, s.lastIndexOf(')JS"'));
}
const RUNTIME = source(path.join(HERE, '..', 'theme_runtime_js.inc'));
const HOME = ['theme_home_js.inc', 'theme_tiles_js.inc', 'theme_folders_js.inc', 'theme_bar_js.inc']
  .map((f) => source(path.join(HERE, '..', f))).join('\n');

const EL = Symbol.for('react.element');
const AnimatedView = { name: 'Animated.View' };
function mocks() {
  const React = {
    createElement(type, props, ...kids) {
      const p = Object.assign({}, props);
      if (kids.length) p.children = kids.length === 1 ? kids[0] : kids;
      return { $$typeof: EL, type, key: null, props: p };
    },
    memo: (type) => type, Fragment: Symbol.for('react.fragment'), Component: function () {},
    useState: (v) => [v, () => {}], useEffect: () => {}, useRef: () => ({ current: null }),
  };
  const jsxRuntime = {
    Fragment: React.Fragment,
    jsx: (type, props, key) => ({ $$typeof: EL, type, key: key == null ? null : key, props }),
    jsxs: (type, props, key) => ({ $$typeof: EL, type, key: key == null ? null : key, props }),
  };
  const rn = {
    AppRegistry: { runApplication() {}, registerComponent() {} },
    StyleSheet: { create: (o) => o },
    FontSizePS: { Size20: 20, Size24: 24, Size36: 36, Size5X: 120 }, View: 'View', Text: 'Text',
    Image: 'Image', findNodeHandle: () => null, UIManager: {},
    Animated: { View: AnimatedView, spring: (v, c) => c, timing: (v, c) => c },
  };
  return { React, jsxRuntime, rn };
}
const LOGS = [];
function boot(cfg) {
  for (const k of ['__aniketosThemeRT', '__aniketosTheme', '__aniketos', '__aniketosConfig',
                   '__aniketosModules', '__aniketosDiag'])
    delete globalThis[k];
  const listeners = [];
  globalThis.__aniketosModules = (cb) => { listeners.push(cb); };
  globalThis.__aniketosDiag = () => { const d = () => {}; d.summary = () => {}; return d; };
  globalThis.__aniketosTheme = Object.assign({ app: 'home', debug: false, layout: null }, cfg);
  (0, eval)(RUNTIME);
  (0, eval)(HOME);
  const feed = (exports, id) => { for (const l of listeners) l({ exports }, id); };
  return { T: globalThis.__aniketosThemeRT, feed };
}
console.log = ((print) => (m) => {
  const line = String(m);
  LOGS.push(line);
  if (!/^ANIKETOS/.test(line)) print(line);
})(console.log);
const wait = (ms) => new Promise((ok) => setTimeout(ok, ms));
const events = (name) => LOGS.filter((l) => l.indexOf('ANIKETOS:theme|' + name + '|') === 0)
  .map((l) => JSON.parse(l.slice(('ANIKETOS:theme|' + name + '|').length)));
const layoutLines = (from) => LOGS.slice(from).filter((l) => /\|layout\|/.test(l)).join(' ');

// the bundle's Cached list (module 59 shape): findBy on the prototype, findById through it
function Cached(array) { this._array = array; }
Cached.prototype.findBy = function (key, value) {
  for (const e of this._array) if (e && e[key] === value) return e;
  return undefined;
};
Cached.prototype.findById = function (id) { return this.findBy('id', id); };
Cached.prototype.pluck = function () { return []; };

const exp = (id, name, bg) => ({ id, experienceName: name, iconPath: null,
                                 bgImagePath: bg ? { uri: bg } : null });
const DATA = [exp('NPXS40047', 'Store', '/system_ex/vsh_asset/bg_NPXS40047.dds'),
              exp('PPSA01547', 'Game', '/user/appmeta/PPSA01547/pic0.png'),
              exp('NPXS40140', 'Media Gallery', null),
              exp('NPXS40071', 'Game Library', null)];

(async () => {
  // ---- 1. measure-only (no theme): no look, only the home module, still reports ----
  const M = mocks();
  const { T, feed } = boot({ name: '', values: {}, measure: true });
  assert.strictEqual(T.measureOnly, true);
  assert.ok(!T.bar && !T.folders, 'bar and folder modules stay out without a theme');
  feed(M.React, 1);
  feed(M.rn, 2);
  feed(M.jsxRuntime, 3);
  feed({ SystemAssets: { getImageUrl: (n) => 'file:///system_ex/vsh_asset/' + n } }, 4);
  feed({ Cached, default() {} }, 5);
  feed({ EXPERIENCE_SIZE: 106, SCALED_EXP_SIZE: 168, MINIMIZED_EXP_MARGIN_TOP: 10 }, 6);
  const tabSheet = M.rn.StyleSheet.create({ spaceSwitcher: {}, spaceSwitcherItem: {},
                                            spaceSwitcherItemText: { fontSize: 36 } });
  const row = M.rn.StyleSheet.create({ experienceTitle: {}, focusContainer: { borderRadius: 1 },
                                       strandContainer: { height: 168 }, container: { height: 168 } });
  const slots = M.rn.StyleSheet.create({ position0: { transform: [] }, selected0: { transform: [] },
                                         position1: { transform: [] }, selected1: { transform: [] },
                                         position2: { transform: [] }, selected2: { transform: [] },
                                         position3: { transform: [] }, selected3: { transform: [] } });
  assert.strictEqual(tabSheet.spaceSwitcherItemText.fontSize, 36, 'stock: tab size untouched');
  M.rn.AppRegistry.runApplication('home', {});
  const T0 = Date.now();

  // the tabs with their glyphs (Home's own text, the caption with the glyph in front)
  const tab = (space, caption) => M.jsxRuntime.jsx('View', { name: 'space-switcher-' + space, focusable: true,
    children: M.jsxRuntime.jsx('Text', { style: [tabSheet.spaceSwitcherItemText, null], children: caption }) });
  tab('game', ' Games');
  tab('media', [' ', { $$typeof: EL }]);
  tab('aniketos-1', 'Plain');

  // the row and the background cache Home looks the focused tile up in
  const strand = (sel) => M.jsxRuntime.jsx('List', { data: DATA, selectedItem: sel,
                                                      renderItem() {}, keyExtractor() {} });
  strand('PPSA01547');
  const bgCache = new Cached([{ id: 'NPXS40047', bgImagePath: { uri: 'file:///system_ex/vsh_asset/bg_NPXS40047.dds' } },
                              { id: 'NPXS40140', bgImagePath: { uri: 'file:///system_ex/vsh_asset/bg_NPXS40110.dds', basemat: 'Linear' } },
                              { id: 'NPXS40071', bgImagePath: { blurUri: 'file:///system_ex/vsh_asset/bg_NPXS40071.dds' } }]);
  const experiences = new Cached([DATA[1]]);
  experiences.findById('PPSA01547');             // a list of experiences: not the background cache
  bgCache.findById('NPXS40047');                 // Home's focus lookup: the cache is kept
  await wait(900);
  const tiles = events('tile');
  assert.strictEqual(tiles.length, 4);
  assert.strictEqual(tiles[2].t.bg, '/system_ex/vsh_asset/bg_NPXS40110.dds', 'Media Gallery: Home\'s own art');
  assert.strictEqual(tiles[3].t.bg, '/system_ex/vsh_asset/bg_NPXS40071.dds', 'blurUri when no uri');
  assert.strictEqual(tiles[1].t.bg, '/user/appmeta/PPSA01547/pic0.png', 'no cache entry: the tile\'s own');
  console.log('ok: background art from Home\'s background cache');

  // ---- 2. the slot boxes as the focused tile and its neighbours ----
  const slot = (n, box) => {
    const el = M.jsxRuntime.jsx(AnimatedView, { style: slots['selected' + n], children: null });
    el.props.ref({ measureInWindow: (cb) => cb(...box) });
  };
  slot(0, [-200, 600, 106, 106]);   // off screen: dropped
  slot(1, [50, 600, 106, 106]);
  slot(2, [172, 570, 168, 168]);
  slot(3, [360, 600, 106, 106]);
  const fc = M.jsxRuntime.jsx('View', { style: row.focusContainer });
  assert.ok(!fc.props.ref, 'a tile\'s focusContainer is not measured');
  await wait(Math.max(0, 4200 - (Date.now() - T0)));  // the start's reports are over
  let before = LOGS.length;
  T.report();
  await wait(1200); // after the start's last report: within a second, so coalesced
  let lines = layoutLines(before);
  assert.ok(/ tileFocus=172,570,168,168/.test(lines), 'focus: the widest slot');
  assert.ok(/ tilePrev=50,600,106,106/.test(lines), 'the tile before');
  assert.ok(/ tileNext=360,600,106,106/.test(lines), 'the tile after');
  assert.ok(/ tileNext2=0,0,0,0/.test(lines), 'no second tile: zeros');
  assert.ok(!/ focusFrame=/.test(lines), 'focusContainer is every tile\'s wrapper: no box');
  assert.ok(!/ slot\d+=/.test(lines), 'slots never sent by their own name');
  // a measure without the scale (11.40): no slot wider than the others, so no tile boxes at all
  await wait(1100);
  slot(2, [172, 600, 106, 106]);
  before = LOGS.length;
  T.report();
  await wait(1200);
  lines = layoutLines(before);
  assert.ok(/ tileFocus=0,0,0,0/.test(lines) && / tileNext=0,0,0,0/.test(lines) && / tilePrev=0,0,0,0/.test(lines), 'no widest slot: zeros');
  console.log('ok: focused tile and neighbours measured, none without a widest slot');

  // ---- 3. reports at most once a second, coalesced ----
  await wait(1100);
  before = LOGS.length;
  T.report();
  T.report();
  T.report();
  await wait(300);
  const count = () => LOGS.slice(before).filter((l) => /\|layout\|/.test(l)).length;
  assert.strictEqual(count(), 1, 'the first at once, the others not within a second');
  await wait(1000);
  assert.strictEqual(count(), 2, 'the two calls after it: one report');
  console.log('ok: box reports once a second, coalesced');

  // ---- 4. |home: stock look, sizes, glyphs, the values the row used ----
  await wait(Math.max(0, 6300 - (Date.now() - T0)));
  const home = events('home').pop();
  assert.strictEqual(home.theme, '');
  assert.strictEqual(home.themed, false);
  assert.strictEqual(home.font, 36);
  assert.strictEqual(home.font_stock, 36);
  assert.deepStrictEqual(home.font_sizes, [20, 24, 36], 'FontSizePS without 5X sizes');
  assert.deepStrictEqual(home.glyphs, { game: 'efce', media: 'efcf' });
  assert.strictEqual(home.pad, null);
  assert.strictEqual(home.row.stock_tile, 106);
  assert.strictEqual(home.row.tileSize, 106);
  console.log('ok: |home without a theme: stock sizes, glyphs, row values');

  // ---- 5. row reports: no lifetime cap, at most one a second ----
  const t0 = events('focus').length;
  for (let i = 0; i < 30; i++) { strand(i % 2 ? 'NPXS40047' : 'NPXS40071'); await wait(40); }
  await wait(1300);
  assert.strictEqual(events('focus').length - t0, 1, 'a burst of focus moves: one report once settled');
  for (let i = 0; i < 4; i++) { strand(i % 2 ? 'NPXS40047' : 'NPXS40071'); await wait(1100); }
  assert.strictEqual(events('focus').length - t0, 5, 'settled moves are each reported');
  assert.strictEqual(T.errors, 0, 'no errors');
  console.log('ok: row reports rate-limited, no cap');

  // ---- 6. a theme: its sizes and name, Home's stock size kept ----
  LOGS.length = 0;
  const M2 = mocks();
  const B = boot({ name: 'Big', values: { tabsFontSize: 20, rowGapAfter: 30 } });
  assert.strictEqual(B.T.measureOnly, false);
  B.feed(M2.React, 1);
  B.feed(M2.rn, 2);
  B.feed(M2.jsxRuntime, 3);
  const ts = M2.rn.StyleSheet.create({ spaceSwitcher: {}, spaceSwitcherItem: {},
                                       spaceSwitcherItemText: { fontSize: 36 } });
  assert.strictEqual(ts.spaceSwitcherItemText.fontSize, 20, 'the theme size');
  M2.rn.AppRegistry.runApplication('home', {});
  await wait(2200);
  const h2 = events('home').pop();
  assert.deepStrictEqual([h2.theme, h2.themed, h2.font, h2.font_stock, h2.row.rowGapAfter],
                         ['Big', true, 20, 36, 30]);
  assert.strictEqual(B.T.errors, 0);
  console.log('ok: |home with a theme: its name, size and Home\'s stock size');
  console.log('ok: round-5 Home theme reports');
  process.exit(0);
})().catch((e) => { console.error(e); process.exit(1); });
