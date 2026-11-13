// Smoke test of the round-4 Home theme additions: the row as Home draws it
// (|tile and |focus lines from the strand's own data), the firmware's
// default background, which custom tabs Home's own script went in with
// (|home), and the measured boxes (1 s timeout, native-tag fallback, strand
// standing in for tiles, the bar union, our bar icon). Mock React /
// react-native / JSX runtime, the scripts in the injector's order.
// usage: node home_r4_test.js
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
function mocks(ui) {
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
    FontSizePS: { SizeNormal: 24 }, View: 'View', Text: 'Text', Image: 'Image',
    findNodeHandle: (inst) => (inst && inst.tag) || null,
    UIManager: ui || {},
    Animated: { spring: (v, c) => c, timing: (v, c) => c },
  };
  return { React, jsxRuntime, rn };
}
const LOGS = [];
function boot(values, layout) {
  for (const k of ['__aniketosThemeRT', '__aniketosTheme', '__aniketos', '__aniketosConfig',
                   '__aniketosModules', '__aniketosDiag'])
    delete globalThis[k];
  const listeners = [];
  globalThis.__aniketosModules = (cb) => { listeners.push(cb); };
  globalThis.__aniketosDiag = () => { const d = () => {}; d.summary = () => {}; return d; };
  globalThis.__aniketosTheme = { app: 'home', name: 'R4', values, layout, debug: false };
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

const LAYOUT = { dir: '/user/data/AniketosHEN/covers/', files: [], folderIcons: [], folders: [],
                 defaultIcon: '', order: { game: [], media: [] }, covers: {}, backgrounds: {},
                 video: '', strings: {} };
const exp = (id, name, icon, bg) => ({
  id, experienceName: name, iconPath: icon ? { uri: icon } : null,
  bgImagePath: bg ? { uri: bg, basemat: 'None' } : null,
  fallbackIconPath: { uri: 'texture_app_fallback' } });
const DATA = [
  exp('NPXS40047', 'PlayStation Store', 'file:///system_ex/rnps/apps/NPXS40047/icon0.png?ts=1',
      '/system_ex/vsh_asset/bg_NPXS40047.dds'),
  exp('PPSA01547', 'Gra Łódź', '/user/appmeta/PPSA01547/icon0.png?ts=99',
      '/user/appmeta/PPSA01547/pic0.png?ts=99'),
  exp('PPSA01548', 'No art', null, null),
  exp('NPXS40071', 'Game Library', 'texture_app_broken', null),
];

(async () => {
  const UI = { measureInWindow(tag, cb) { if (tag === 9) cb(84, 0, 1752, 126); } };
  const M = mocks(UI);
  const { T, feed } = boot({}, LAYOUT);
  feed(M.React, 1);
  feed(M.rn, 2);
  feed(M.jsxRuntime, 3);
  feed({ SystemAssets: { getImageUrl: (n) => 'file:///system_ex/vsh_asset/' + n } }, 4);
  const sheets = {
    bar: M.rn.StyleSheet.create({ container: { flex: 1 }, spaceSwitcherWrapper: { marginLeft: 84 },
                                  systemWrapper: { marginRight: 84 } }),
    row: M.rn.StyleSheet.create({ experienceTitle: {}, focusContainer: {}, strandContainer: { height: 168 },
                                  container: { height: 168 } }),
  };
  M.rn.AppRegistry.runApplication('home', {});
  const T0 = Date.now();
  assert.ok(M.jsxRuntime.jsx.__aniketosTheme, 'stock theme: the element hook is on');

  // ---- 1. the row: one |tile line per tile, then |focus with the default background ----
  const strand = (sel) => M.jsxRuntime.jsx('List', { data: DATA, selectedItem: sel,
                                                      renderItem() {}, keyExtractor() {} });
  strand('PPSA01547');
  strand('PPSA01547');
  await wait(900);
  const tiles = events('tile');
  assert.strictEqual(tiles.length, 4, 'one line per tile');
  assert.deepStrictEqual(tiles.map((t) => [t.s, t.i, t.n]),
                         [['game', 0, 4], ['game', 1, 4], ['game', 2, 4], ['game', 3, 4]]);
  assert.deepStrictEqual(tiles[0].t, { id: 'NPXS40047', name: 'PlayStation Store', kind: 'store',
    icon: '/system_ex/rnps/apps/NPXS40047/icon0.png', bg: '/system_ex/vsh_asset/bg_NPXS40047.dds' });
  assert.strictEqual(tiles[1].t.name, 'Gra Łódź', 'name kept (sent as \\u escapes)');
  assert.strictEqual(tiles[1].t.kind, 'game');
  assert.strictEqual(tiles[1].t.icon, '/user/appmeta/PPSA01547/icon0.png', 'no ?ts');
  assert.deepStrictEqual([tiles[2].t.icon, tiles[2].t.bg], ['', ''], 'no art: empty');
  assert.deepStrictEqual([tiles[3].t.kind, tiles[3].t.icon], ['system', ''], 'named texture: no path');
  for (const l of LOGS) for (let i = 0; i < l.length; i++) assert.ok(l.charCodeAt(i) < 0x80, 'ASCII lines');
  let focus = events('focus');
  assert.deepStrictEqual(focus, [{ s: 'game', focus: 'PPSA01547', open: '',
                                   stock: '/system_ex/vsh_asset/bg_hub_default.dds' }]);
  console.log('ok: the row as Home draws it, focus and the default background');

  // ---- 2. a new focus sends only |focus; the same row is not sent again ----
  strand('NPXS40071');
  await wait(900);
  assert.strictEqual(events('tile').length, 4, 'tiles not sent again');
  focus = events('focus');
  assert.strictEqual(focus.length, 2);
  assert.strictEqual(focus[1].focus, 'NPXS40071');
  console.log('ok: a focus change sends one line');

  // ---- 3. Media row: its own space ----
  const media = [exp('PPSA09999', 'App', '/user/appmeta/PPSA09999/icon0.png', null),
                 exp('NPXS40139', 'Media Gallery', '/system_ex/rnps/apps/NPXS40139/icon0.png', null)];
  M.jsxRuntime.jsx('List', { data: media, selectedItem: 'PPSA09999', renderItem() {}, keyExtractor() {} });
  await wait(1200); // round 5: at most one row report a second
  const mt = events('tile').filter((t) => t.s === 'media');
  assert.deepStrictEqual(mt.map((t) => t.t.kind), ['app', 'system']);
  assert.strictEqual(events('focus').pop().s, 'media');
  console.log('ok: the Media row');

  // ---- 3b. a custom tab's row: no marker tile, its space from the row element ----
  M.jsxRuntime.jsx('Row', { loadComponents: true, selected: true, spaceId: 'aniketos-k1' });
  M.jsxRuntime.jsx('List', { data: [exp('PPSA00007', 'Seven', '/user/appmeta/PPSA00007/icon0.png', null)],
                             selectedItem: 'PPSA00007', renderItem() {}, keyExtractor() {} });
  await wait(1200);
  const kt = events('tile').filter((t) => t.s === 'aniketos-k1');
  assert.deepStrictEqual(kt.map((t) => [t.t.id, t.t.kind]), [['PPSA00007', 'app']]);
  console.log('ok: a custom tab row takes the row element\'s space');

  // ---- 4. boxes: 1 s timeout, native tag, strand for tiles, bar union, our icon ----
  const tabs = M.jsxRuntime.jsx('View', { name: 'space-switcher' });
  tabs.props.ref({ measureInWindow: (cb) => cb(84, 30, 600, 66) });
  const sys = M.jsxRuntime.jsx('View', { style: [sheets.bar.systemWrapper] });
  sys.props.ref({ measureInWindow: (cb) => cb(1300, 30, 536, 66) });
  const st = M.jsxRuntime.jsx('View', { style: sheets.row.strandContainer });
  st.props.ref({ tag: 9 });                                  // no measureInWindow: native tag
  const hen = M.jsxRuntime.jsx('View', { testID: 'aniketos-hen' });
  hen.props.ref({ measureInWindow: (cb) => cb(1250, 35, 104, 56) });
  const silent = M.jsxRuntime.jsx('View', { testID: 'system-settings' });
  silent.props.ref({ measureInWindow: () => {} });           // never answers
  await wait(2600); // round 5: reports already planned finish first (one a second)
  const before = LOGS.length;
  T.report();
  await wait(300);
  assert.strictEqual(LOGS.slice(before).filter((l) => /\|layout\|/.test(l)).length, 0, 'waits for answers');
  await wait(900);
  const lines = LOGS.slice(before).filter((l) => /\|layout\|/.test(l)).join(' ');
  assert.ok(/ tabs=84,30,600,66/.test(lines), 'tabs');
  assert.ok(/ tiles=84,0,1752,126/.test(lines), 'the strand stands in for tiles (native tag)');
  assert.ok(!/ strand=/.test(lines), 'strand never sent by its own name');
  assert.ok(/ henIcon=1250,35,104,56/.test(lines), 'our bar icon');
  assert.ok(/ bar=84,30,1752,66/.test(lines), 'bar = union of tabs and system');
  assert.ok(!/ settings=/.test(lines), 'the silent box is left out after 1 s');
  assert.deepStrictEqual(T.boxes.bar, [84, 30, 1752, 66]);
  console.log('ok: boxes after 1 s, native tag, strand, bar union, our icon');

  // ---- 5. |home: the custom tabs Home's own script went in with (sent 2 s
  //      and 6 s after the first render; the first one came before our
  //      Home script was there) ----
  assert.ok(events('home').every((e) => e.script === false && e.tabs.length === 0 && e.font === 0),
            'script not in yet: no custom tab');
  const homeBefore = events('home').length;
  globalThis.__aniketos = { patched: { spaceIds: 3 }, tabCtx: {} };
  globalThis.__aniketosConfig = { tabs: [{ id: 'aniketos-1' }, { id: 'aniketos-2' }] };
  await wait(Math.max(0, 6300 - (Date.now() - T0)));
  strand('PPSA01548'); // round 5: a row report sends |home again when it changed
  await wait(1300);
  assert.deepStrictEqual(events('home').slice(homeBefore).map((e) => ({ script: e.script, tabs: e.tabs })),
                         [{ script: true, tabs: ['aniketos-1', 'aniketos-2'] }]);
  assert.ok(events('home').every((e) => typeof e.font === 'number'), 'the tab text size goes with it');
  assert.strictEqual(T.errors, 0, 'no errors');
  console.log('ok: |home reports the custom tabs Home really draws');
  console.log('ok: round-4 Home theme additions');
})().catch((e) => { console.error(e); process.exit(1); });
