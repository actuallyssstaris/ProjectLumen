// Themes: Node smoke test of the apps page script (theme_apps_js.inc).
// Not compiled into the HEN. Usage, from the repository root:
//   node source/shellui/src/aniketos_shell/rn_scripts/themes/tests/apps_smoke_test.js
// Each scenario runs in its own VM context: a mock prelude, the theme config
// (contract 4.3), the theme runtime, the apps script, then mock modules shaped
// like the game hub, Media hub, Settings, Trophies and Home sheets and elements.
// The runtime is ws-home's theme_runtime_js.inc when it exists, otherwise the
// minimal stand-in below that follows contract 4.5 (pass --stand-in to force it).
'use strict';
const fs = require('fs'), path = require('path'), vm = require('vm'), assert = require('assert');

const here = __dirname;
function rawJs(file) {
  const s = fs.readFileSync(file, 'utf8');
  return s.slice(s.indexOf('R"JS(') + 5, s.lastIndexOf(')JS"'));
}
const appsSrc = rawJs(path.join(here, '..', 'theme_apps_js.inc'));
const runtimeFile = path.join(here, '..', 'theme_runtime_js.inc');
const useRealRuntime = fs.existsSync(runtimeFile) && process.argv.indexOf('--stand-in') < 0;

// Every byte evaluated on the console is ASCII, and the raw string ends once.
const incText = fs.readFileSync(path.join(here, '..', 'theme_apps_js.inc'));
assert.ok(incText.every((b) => b === 10 || (b >= 32 && b <= 126)), 'theme_apps_js.inc is plain ASCII');
assert.strictEqual(incText.toString().split(')JS"').length, 2, ')JS" exactly once');

// Contract 4.5, as small as the apps script needs it.
const STAND_IN = `(function () {
  var cfg = globalThis.__aniketosTheme;
  if (!cfg || globalThis.__aniketosThemeRT) return;
  var mods = [], wrappedJsx = false, diag = globalThis.__aniketosDiag('ThemeRuntime');
  var T = globalThis.__aniketosThemeRT = { app: cfg.app, name: cfg.name, V: cfg.values, React: null, rn: null,
    errors: 0, off: {}, HIDE: {}, doneList: [], logs: [],
    log: function (t) { T.logs.push(String(t)); },
    done: function (w) { if (T.doneList.indexOf(w) < 0) { T.doneList.push(w); diag(w, true); } },
    fail: function (where, e) { T.errors++; T.logs.push('error ' + where + ': ' + e); },
    fontSize: function (px) {
      var t = T.rn && T.rn.FontSizePS, best = 0;
      if (!t || !(px > 0)) return 0;
      for (var k in t) if (typeof t[k] === 'number' && t[k] > 0 && k.indexOf('5X') < 0 &&
                           (!best || Math.abs(t[k] - px) < Math.abs(best - px))) best = t[k];
      return best;
    },
    color: function (s) { return typeof s === 'string' && /^#([0-9a-f]{6}|[0-9a-f]{8})$/i.test(s) ? s : ''; },
    register: function (m) { if (m && m.name && m.apps && m.apps.indexOf(T.app) >= 0) mods.push(m); }
  };
  function each(hook, args) {
    for (var i = 0; i < mods.length; i++) {
      var m = mods[i];
      if (typeof m[hook] !== 'function' || T.off[m.name]) continue;
      try { var r = m[hook].apply(null, args); if (r !== undefined) return r; }
      catch (e) { T.fail(m.name + '.' + hook, e); if ((m.throws = (m.throws || 0) + 1) >= 5) T.off[m.name] = true; }
    }
  }
  function wrap(fn) {
    return function (type, props, key) {
      for (var i = 0; i < mods.length; i++) {
        var m = mods[i];
        if (typeof m.element !== 'function' || T.off[m.name]) continue;
        var r;
        try { r = m.element(type, props); }
        catch (e) { T.fail(m.name + '.element', e); if ((m.throws = (m.throws || 0) + 1) >= 5) T.off[m.name] = true; continue; }
        if (r === T.HIDE) return null;
        if (r && typeof r === 'object') props = r;
      }
      return fn.call(this, type, props, key);
    };
  }
  globalThis.__aniketosModules(function (module, id) {
    var exp = module && module.exports;
    if (!exp || typeof exp !== 'object') return;
    if (!T.rn && exp.AppRegistry && exp.StyleSheet && exp.FontSizePS) {
      T.rn = exp;
      var create = exp.StyleSheet.create;
      exp.StyleSheet.create = function (s) {
        for (var i = 0; i < mods.length; i++)
          if (typeof mods[i].styles === 'function' && !T.off[mods[i].name])
            try { mods[i].styles(s); } catch (e) { T.fail(mods[i].name + '.styles', e); }
        return create.apply(this, arguments);
      };
    }
    if (!T.React && typeof exp.createElement === 'function' && typeof exp.useState === 'function') T.React = exp;
    if (!wrappedJsx && typeof exp.jsx === 'function' && typeof exp.jsxs === 'function' && 'Fragment' in exp) {
      wrappedJsx = true;
      exp.jsx = wrap(exp.jsx);
      exp.jsxs = wrap(exp.jsxs);
    }
    each('module', [exp, id]);
  }, diag, 'theme modules');
})();`;

// Stock values of the 61 ws-apps fields (catalog stock, TJS:236-547).
const STOCK = {
  titleX: 0, titleY: 0, titleFontSize: 0, titleColor: '', titleFontStyle: '', titleAlign: '', buttonsX: 0, buttonsY: 0,
  hideTitle: false, hideButtons: false, hideMediaButtons: false, hideMore: false, hideFriends: false, hideHints: false,
  hideTrophies: false, hideActivities: false, hideNews: false, hideRecommendations: false, hideTournaments: false,
  hideCommunity: false, hideHubStore: false, hideAbout: false, hideHubIds: '',
  sysOn: false, sysTrophies: true, sysTrophyColor: '#ffffff', sysTrophyOpacity: 0.08, sysTrophyCorners: 16,
  sysTrophyGap: 8, sysTrophyBorderColor: '#ffffff', sysTrophyBorderWidth: 0, sysTrophyNoLine: true,
  sysRowColor: '#ffffff', sysRowOpacity: 0.08, sysRowCorners: 24, sysRowGap: 0, sysRowBorderColor: '#ffffff',
  sysRowBorderWidth: 0, sysNoSeparators: true, sysListX: 0, sysListY: 0, sysListCorners: 0, sysTabCorners: 0,
  sysSideTextColor: '', sysSideTextDimColor: '', sysTitleColor: '', sysIconColor: '', sysTextDimColor: '',
  sysSwitchOnColor: '', sysSwitchOffColor: '', sysSwitchThumbColor: '', sysSwitchThumbOffColor: '',
  sysSwitchIconColor: '', sysSwitchCorners: 0, sysSwitchKnobCorners: 0,
  menuMove: false, menuX: 0, menuY: 0, menuNoDim: false, menuOffline: false, menuHideIds: '',
};
assert.strictEqual(Object.keys(STOCK).length, 61, 'the 61 ws-apps fields');
const FONT_SIZES = { SIZE_1: 72, SIZE_2: 54, SIZE_3: 45, SIZE_4: 36, SIZE_5: 30, SIZE_6: 27, SIZE_7: 24, SIZE_8: 21,
                     SIZE_9: 18, SIZE_10: 15, SIZE_5X: 99 };
const ALLOWED_SIZES = [72, 54, 45, 36, 30, 27, 24, 21, 18, 15];

// One app start: returns {ctx, rn, jsx, feed, T}.
function start(app, values) {
  const feeds = [], diags = [];
  const ctx = vm.createContext({ console: { log() {} }, Promise, setTimeout() { return 0; }, clearTimeout() {},
                                 setInterval() { return 0; }, clearInterval() {} });
  ctx.globalThis = ctx;
  ctx.__aniketosModules = (cb) => { feeds.push(cb); };
  ctx.__aniketosModules.describe = () => 'test';
  ctx.__aniketosDiag = () => { const d = (w, ok, det) => diags.push([w, ok, det]); d.summary = () => {}; return d; };
  ctx.__aniketosTheme = { app, name: 'Test', values: Object.assign({}, STOCK, values), debug: false };
  vm.runInContext(useRealRuntime ? rawJs(runtimeFile) : STAND_IN, ctx, { filename: 'aniketos-theme-runtime.js' });
  vm.runInContext(appsSrc, ctx, { filename: 'aniketos-theme-apps.js' });
  const feed = (exports, id) => feeds.forEach((cb) => cb({ exports }, id));
  const rn = { AppRegistry: { runApplication() {} }, FontSizePS: Object.assign({}, FONT_SIZES), Text: 'Text',
               StyleSheet: { create: (s) => s, flatten: (st) => (Array.isArray(st) ? Object.assign({}, ...st.map((x) => (Array.isArray(x) ? rn.StyleSheet.flatten(x) : x || {}))) : st || {}) } };
  const React = { createElement: (type, props) => ({ type, props: props || {} }), useState: (v) => [v, () => {}],
                  Fragment: 'Fragment' };
  const jsxRt = { jsx: (type, props, key) => ({ type, props, key }), jsxs: (type, props, key) => ({ type, props, key }),
                  Fragment: 'Fragment' };
  feed(React, 1);
  feed(rn, 2);
  feed(jsxRt, 3);
  return { ctx, rn, jsx: (t, p, k) => jsxRt.jsx(t, p, k), feed, T: ctx.__aniketosThemeRT, diags };
}
function frozenCopy(o) { return JSON.parse(JSON.stringify(o)); }
// values made in the VM have the VM's prototypes: compare as plain data
function same(a, b, m) { assert.deepStrictEqual(frozenCopy(a), frozenCopy(b), m || "same values"); }
// jsx through the wrapper; the caller's props must stay untouched
function render(app, type, props, key) {
  const before = frozenCopy(props);
  const out = app.jsx(type, props, key);
  assert.deepStrictEqual(frozenCopy(props), before, 'props of ' + type + ' not mutated');
  return out;
}
const noErrors = (a, what) => assert.strictEqual(a.T.errors, 0, what + ': ' + JSON.stringify(a.T.logs || []));

// 1. Stock theme: nothing changes in any app, no errors.
for (const app of ['home', 'hub', 'media', 'library', 'settings', 'trophy']) {
  const a = start(app, {});
  const sheet = { logoImage: {}, conceptName: { fontSize: 36 }, textTitle: {}, ctaContainer: {} };
  const created = a.rn.StyleSheet.create(sheet);
  same(frozenCopy(created), { logoImage: {}, conceptName: { fontSize: 36 }, textTitle: {}, ctaContainer: {} });
  for (const [type, props] of [['RCTMenuListButton', { showSeparator: true, style: { height: 80 } }],
                               ['RCTListViewPS', {}], ['RCTView', { testID: 'title-list-item', style: { height: 146 } }],
                               ['View', { testID: 'wrapper-trophy-tile' }], ['View', { style: created.ctaContainer }],
                               ['Menu', { contextItems: [{ key: 'MENU_ID_CHECK_PATCH-0' }], globalItems: [],
                                          targetComponent: 1, onRequestClose() {} }]]) {
    const out = render(a, type, props);
    assert.ok(out && out.props === props, app + ': stock ' + type + ' unchanged');
  }
  noErrors(a, 'stock ' + app);
}

// 2. Game hub: title, buttons and hidden parts.
{
  const a = start('hub', { titleX: 20, titleY: -10, titleFontSize: 40, titleColor: '#ff0000', titleFontStyle: 'element font',
                           titleAlign: 'center', buttonsY: 12, hideButtons: true, hideMore: true, hideFriends: true,
                           hideTrophies: true, hideHubIds: 'foo*, *bar', hideActivities: true, hideHints: true,
                           hideTitle: true });
  const title = a.rn.StyleSheet.create({ logoImage: { width: 400 }, conceptName: { fontSize: 54 }, textTitle: {} });
  assert.strictEqual(title.conceptName.fontSize, 36, 'title size snapped to FontSizePS');
  assert.ok(ALLOWED_SIZES.indexOf(title.conceptName.fontSize) >= 0);
  assert.strictEqual(title.conceptName.color, '#ff0000');
  assert.strictEqual(title.conceptName.textAlign, 'center');
  assert.strictEqual(title.conceptName.fontWeight, 'bold');
  assert.strictEqual(title.conceptName.fontStyle, 'italic');
  same(title.textTitle.transform, [{ translateX: 20 }, { translateY: -10 }]);
  a.rn.StyleSheet.create(title); // the same objects again: moved once only
  assert.strictEqual(title.textTitle.transform.length, 2, 'shift applied once');
  const cta = a.rn.StyleSheet.create({ ctaContainer: { flexDirection: 'row' }, preCtaContainer: {} });
  same(cta.ctaContainer.transform, [{ translateY: 12 }]);
  const buttons = render(a, 'View', { style: [cta.ctaContainer, { margin: 2 }] });
  assert.strictEqual(a.rn.StyleSheet.flatten(buttons.props.style).display, 'none', 'Play row hidden');
  assert.strictEqual(render(a, 'View', { testID: 'wrapper-trophy-tile' }), null, 'trophies hidden');
  assert.strictEqual(render(a, 'View', { testID: 'foo-strand' }), null, 'hideHubIds prefix');
  assert.strictEqual(render(a, 'View', { testID: 'x-bar' }), null, 'hideHubIds suffix');
  assert.ok(render(a, 'View', { testID: 'news-grid' }), 'news kept');
  assert.strictEqual(render(a, 'View', { emptyHeaderIconId: 'friend' }), null, 'friends card hidden');
  assert.strictEqual(render(a, 'View', { model: { isOverflowButton: () => true } }), null, '... hidden');
  assert.strictEqual(render(a, 'View', { title: 'Activities' }), null, 'activities by title');
  assert.strictEqual(render(a, 'View', { r3: 1, l3: 1, enableBackground: true, triangle: 1 }), null, 'key guide hidden');
  const t = render(a, 'Text', { style: title.textTitle, children: 'Game' });
  assert.strictEqual(a.rn.StyleSheet.flatten(t.props.style).opacity, 0, 'hideTitle');
  // module hooks: friends and hints
  const hubExp = { useIsFriendsWhoPlayEnabled: () => true, useSystemVoice: () => [() => 'set', 1] };
  a.feed(hubExp, 10);
  assert.strictEqual(hubExp.useIsFriendsWhoPlayEnabled(), false);
  assert.strictEqual(hubExp.useSystemVoice()[0](), undefined, 'hint setter silenced');
  // opened from the Game Library: buttons, trophies and title are kept
  render(a, 'Provider', { value: { isStandaloneMode: true, queryParams: {} } });
  assert.notStrictEqual(a.rn.StyleSheet.flatten(render(a, 'View', { style: [cta.ctaContainer] }).props.style).display, 'none');
  assert.ok(render(a, 'View', { testID: 'wrapper-trophy-tile' }), 'Library keeps trophies');
  noErrors(a, 'hub');
}

// 3. Media hub: poster and container hidden, poster title look.
{
  const a = start('media', { hideMediaButtons: true, titleX: 5, titleFontSize: 28 });
  assert.strictEqual(render(a, 'View', { testID: 'hubsdk-hub-container' }), null);
  assert.strictEqual(render(a, 'Poster', { mainButtonComponent: {}, mainText: 'x' }), null);
  const look = render(a, 'Text', { testID: 'poster-main-text', style: { fontSize: 36 } });
  const flat = a.rn.StyleSheet.flatten(look.props.style);
  assert.strictEqual(flat.fontSize, 27, '28 snaps to 27, never a raw size');
  same(flat.transform, [{ translateX: 5 }, { translateY: 0 }]);
  const kept = a.rn.StyleSheet.create({ ctaContainer: {} });
  assert.strictEqual(kept.ctaContainer.transform, undefined, 'Media sheets stay stock');
  noErrors(a, 'media');
}

// 4. Settings rows, lists and slots.
{
  const a = start('settings', { sysOn: true, sysRowColor: '#102030', sysRowOpacity: 0.5, sysRowGap: 10,
                                sysRowBorderWidth: 2, sysRowBorderColor: '#ffffff80', sysListX: 30 });
  const row = render(a, 'RCTMenuListButton', { showSeparator: true, style: { height: 80 } });
  const rs = a.rn.StyleSheet.flatten(row.props.style);
  assert.strictEqual(rs.backgroundColor, 'rgba(16,32,48,0.5)');
  assert.strictEqual(rs.borderRadius, 24);
  assert.strictEqual(rs.marginVertical, 5);
  assert.strictEqual(rs.borderColor, 'rgba(255,255,255,0.502)');
  assert.strictEqual(row.props.showSeparator, false);
  const popup = { isPopupMenuItem: true, style: {} };
  assert.strictEqual(render(a, 'RCTMenuListButton', popup).props, popup, 'popup items stay stock');
  const list = render(a, 'RCTListViewPS', { style: {} });
  assert.strictEqual(list.props.showSeparator, false);
  same(a.rn.StyleSheet.flatten(list.props.style).transform, [{ translateX: 30 }, { translateY: 0 }]);
  assert.strictEqual(a.rn.StyleSheet.flatten(render(a, 'RCTListItemPS', { style: { height: 90 } }).props.style).height, 100);
  const noHeight = { style: {} };
  assert.strictEqual(render(a, 'RCTListItemPS', noHeight).props, noHeight);
  noErrors(a, 'settings');
}

// 5. Trophies list.
{
  const a = start('trophy', { sysOn: true });
  assert.strictEqual(render(a, 'RCTListViewPS', {}).props.showSeparator, false, 'trophy separators off');
  const r = render(a, 'RCTView', { testID: 'title-list-item', style: { height: 146 } });
  const fs2 = a.rn.StyleSheet.flatten(r.props.style);
  assert.strictEqual(fs2.height, 138);
  assert.strictEqual(fs2.marginTop, 4);
  assert.strictEqual(fs2.borderRadius, 16);
  assert.strictEqual(fs2.backgroundColor, 'rgba(255,255,255,0.08)');
  const textPart = { testID: 'title-list-item', style: {} };
  assert.strictEqual(render(a, 'Text', textPart).props, textPart, 'only the native box');
  noErrors(a, 'trophy');
}

// 6. Options menu: Home data filter, element filter, no dim; our rows always stay.
(async () => {
  const ours = ['MENU_ID_ANIKETOS_TABS', 'MENU_ID_ANIKETOS_PLUGINS', 'MENU_ID_ANIKETOS_HIDE', 'MENU_ID_CHEATS',
                'MENU_ID_TROPHY_UNLOCK_ALL'];
  const values = { menuOffline: true, menuNoDim: true,
                   menuHideIds: 'delete, MENU_ID_ANIKETOS_TABS;MENU_ID_CHEATS MENU_ID_MOVE not_a_word' };
  const home = start('home', values);
  const native = ['MENU_ID_CHECK_PATCH', 'MENU_ID_UPDATE_HISTORY', 'MENU_ID_APPLICATION_DELETE', 'MENU_ID_MOVE',
                  'MENU_ID_APPLICATION_INFORMATION'].concat(ours).map((id) => ({ id }));
  native.push({ id: 'MENU_ID_GROUP', subItems: [{ id: 'MENU_ID_SAVE_DATA_MANAGEMENT_PS5_AUTO' }, { id: 'MENU_ID_CHEATS' }] });
  const menuExp = { fetchExperienceOptionsByTitleId: () => Promise.resolve(native.slice()),
                    useKeepInHome: () => ({ keepInHomeComponent: {}, other: 1 }) };
  home.feed(menuExp, 20);
  const ids = (await menuExp.fetchExperienceOptionsByTitleId('PPSA01234')).map((i) => i.id);
  same(ids, ['MENU_ID_APPLICATION_INFORMATION'].concat(ours, ['MENU_ID_GROUP']));
  const group = (await menuExp.fetchExperienceOptionsByTitleId('PPSA01234')).pop();
  same(group.subItems.map((i) => i.id), ['MENU_ID_CHEATS'], 'submenus filtered, ours kept');
  assert.strictEqual(menuExp.useKeepInHome().keepInHomeComponent, null, 'Keep in Home removed');
  noErrors(home, 'home menu');

  const lib = start('library', values);
  const items = ['MENU_ID_CHECK_PATCH-0', 'MENU_ID_APPLICATION_DELETE-1', 'MENU_ID_APPLICATION_INFORMATION-2']
    .concat(ours.map((id, i) => id + '-' + (i + 3))).map((key) => ({ key, props: {} }));
  items.push(null);
  const menu = render(lib, 'OptionsMenu', { contextItems: items, globalItems: [], targetComponent: 7,
                                            onRequestClose() {}, dimBackground: true });
  same(menu.props.contextItems.map((e) => e.key.replace(/-\d+$/, '')),
                         ['MENU_ID_APPLICATION_INFORMATION'].concat(ours));
  assert.strictEqual(menu.props.dimBackground, false);
  noErrors(lib, 'library menu');

  // Settings never gets the menu module; the hub does.
  assert.strictEqual(render(start('settings', values), 'OptionsMenu', { contextItems: items }).props.contextItems, items);
  console.log('ok: apps script (' + (useRealRuntime ? 'theme_runtime_js.inc' : 'stand-in runtime') +
              '): stock unchanged, hub/media/settings/trophy looks, Options menu keeps our rows');
  process.exit(0);
})().catch((e) => { console.error(e); process.exit(1); });
