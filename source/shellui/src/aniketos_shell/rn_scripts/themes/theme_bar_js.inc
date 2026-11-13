/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* The Home theme's top-bar module (contract r2, 8.2), ported from Zhi's
 * theme.js: tab icons (tabIcons), the tabs group (tabsGroup), other symbols
 * for Search and Settings (topIcons), the extra bar buttons (BarExtras,
 * powerPick, TrophyOpener, PadInfo, padRead, padFind, padPercent,
 * padBatteryIcon, padFill), and icons moved out of the bar in focus
 * layers of their own with the controller's way between them, the row
 * and the tabs (outOfBar, detachedIcons, IconCopy, barProps, iconKey,
 * iconKeys, nearest, rowKey, rowLayer, topLayers, seeRow, tileLeftKeys,
 * keepRef).
 *
 * Changed for AniketosHEN:
 * - the power menu's choice goes to ShellUI as ANIKETOS:theme|power|<what>
 *   (ThemeActions::Power, which only logs it until it is enabled);
 * - the labels come from the console language (T.layout.strings);
 * - our HEN button stays in the bar (home_inject_js.inc draws it from the
 *   bar's own Search, also when the theme moves Search out of the bar);
 * - text sizes only from FontSizePS (no raw size as a fallback);
 * - the controller icon and the battery are system icons (IconPS); the
 *   charging bolt is the system's battery_charging icon (no picture of
 *   ZhiThemes);
 * - no measureScreen, worm, pulse or fade-in animations.
 *
 * Plain ES5, ASCII only. */
R"JS((function () {
  var T = globalThis.__aniketosThemeRT;
  if (!T || T.app !== 'home' || typeof T.register !== 'function') return;
  /* round 5: no theme (Home measured for the editor only): nothing of this module */
  if (T.measureOnly) return;
  var V = T.V, L = T.layout || {};
  var STR = L.strings && typeof L.strings === 'object' ? L.strings : {};
  var B = { sysBtn: null, sysWait: [], iconOrig: {}, iconProps: {}, refs: {}, box: {},
            fromRow: null, hubDown: null, switcherRef: null, hubLayerRef: null,
            selected: '', space: 'game', userId: null, pad: null, tabRefs: {} };

  function num(k, d) { var n = Number(V[k]); return isFinite(n) ? n : d; }
  function flag(k, d) { return typeof V[k] === 'boolean' ? V[k] : d; }
  function str(k) { return typeof V[k] === 'string' ? V[k].replace(/^\s+|\s+$/g, '') : ''; }
  function copy(o) { var p = {}; for (var k in o) p[k] = o[k]; return p; }
  function cap(s) { return s.charAt(0).toUpperCase() + s.slice(1); }

  /* ---- icon values: a system icon name ('power', 'x', 'id:ps_plus') or a
     .png of the theme (Icons kind, resolved by ShellUI to a path) ---- */
  var BUTTONS = { x: 'face_cross', cross: 'face_cross', circle: 'face_circle',
    square: 'face_square', triangle: 'face_triangle', r1: 'r1', r2: 'r2', r3: 'r3',
    l1: 'l1', l2: 'l2', l3: 'l3', options: 'options', create: 'create', ps: 'ps',
    touchpad: 'touchpad', up: 'arrow_up', down: 'arrow_down', left: 'arrow_left',
    right: 'arrow_right' };
  function iconId(v) {
    var k = String(v || '').replace(/^\s+|\s+$/g, '').toLowerCase();
    if (!k) return '';
    if (k.indexOf('id:') === 0) return k.slice(3);
    return BUTTONS[k] ? 'controller_key_' + BUTTONS[k] : k;
  }
  function isPicture(v) { return /\.(png|jpe?g)$/i.test(v) || String(v).charAt(0) === '/'; }
  /* a theme picture as ShellUI sees it: a bare name is in the theme's
     icons folder; /data/... is /user/data/... (ShellUI checked the folder) */
  function picturePath(v) {
    v = String(v).replace(/^\s+|\s+$/g, '');
    if (/^\/data\/AniketosHEN\//.test(v)) return '/user' + v;
    if (/^\/user\/data\/AniketosHEN\//.test(v)) return v;
    if (/^[A-Za-z0-9_-][A-Za-z0-9._-]*$/.test(v) && /^[A-Za-z0-9 _.-]+$/.test(T.name))
      return '/user/data/AniketosHEN/themes/' + T.name + '/icons/' + v;
    return '';
  }
  /* an icon of size px: a picture, or the system icon (tinted copy of its
     picture when a colour is given: IconPS draws its own grey) */
  function icon(v, size, color, key) {
    var R = T.React, rn = T.rn;
    if (!R || !rn || typeof v !== 'string' || !v.replace(/\s/g, '')) return null;
    var st = { width: size, height: size };
    if (isPicture(v)) {
      var path = picturePath(v);
      if (!path || !rn.Image) return null;
      if (color) st.tintColor = color;
      return R.createElement(rn.Image, { key: key, source: { uri: 'file://' + path },
                                         resizeMode: 'contain', style: st });
    }
    var Icon = T.Icon || rn.IconPS, id = iconId(v);
    if (!Icon || typeof Icon === 'string') return null;
    if (color && typeof Icon.getImageProps === 'function' && rn.Image) {
      var src = null;
      try { src = (Icon.getImageProps({ iconId: id }) || {}).source; } catch (e) {}
      if (src) {
        st.tintColor = color;
        return R.createElement(rn.Image, { key: key, source: src, resizeMode: 'contain', style: st });
      }
    }
    if (color) st.tintColor = color;
    return R.createElement(Icon, { key: key, iconId: id, style: st });
  }

  /* ---- where the icons are (Zhi's measured 1920x1080 places) ---- */
  var ICONS = { Search: 'search', Settings: 'settings', Profile: 'profile' };
  var ICON_X = { search: 1358, settings: 1462, profile: 1566 };
  var ORDER = ['search', 'settings', 'profile'];
  function detached(pre) { return flag(pre + 'Detached', false); }
  function shown(pre) { return !flag('hide' + cap(pre), false); }
  function iconY(pre) {
    if (detached(pre)) return num(pre + 'DetachedY', 960);
    return 35 + num('iconsY', 0) + num(pre + 'Y', 0);
  }
  function offBar(pre) { return iconY(pre) > 130; }
  function iconsNav() { return flag('iconsNav', true); }
  function iconScreen(pre) {
    if (detached(pre)) return [num(pre + 'DetachedX', 1500), num(pre + 'DetachedY', 960)];
    var gone = 0;
    for (var i = ORDER.indexOf(pre) + 1; i < ORDER.length; i++) {
      var o = ORDER[i];
      if (!shown(o) || (iconsNav() && offBar(o) && !offBar(pre))) gone++;
    }
    return [ICON_X[pre] + 104 * gone + num('iconsX', 0) - num('clockGap', 0) + num(pre + 'X', 0),
            iconY(pre)];
  }
  function tabsStart() {
    var a = str('tabsAlign'), part = a === 'center' ? 0.5 : a === 'right' ? 1 : a === 'left' ? 0 : -1;
    var start = 84 + num('tabsX', 0);
    if (part > 0) start += ((num('tabsWidth', 1752) > 0 ? num('tabsWidth', 1752) : 1752) - 600) * part;
    return start;
  }
  function leftOfTabs(pre) { return !offBar(pre) && iconScreen(pre)[0] + 52 < tabsStart(); }
  function outOfBar(pre) {
    return detached(pre) || (iconsNav() && (offBar(pre) || leftOfTabs(pre)));
  }
  T.bar = { outOfBar: function (pre) { return !!ICON_X[pre] && outOfBar(pre); },
            /* round 5: the battery as the pad info shows it (null: not shown) */
            pad: function () { return flag('padInfoOn', false) ? B.pad || null : null; } };
  function shownIcons() { return ORDER.filter(shown); }
  /* Zhi's 1080p places (126 bar height, 130 below the bar, 172 row start)
     stay here: they decide the first render, before any box is measured,
     and a measured value would move things after it (round 4 keeps them;
     the editor draws from the measured `bar` and `tiles` boxes instead) */
  function rowTop() { return 126 + num('rowOffsetY', 0); }
  function rowMid() { return rowTop() + (num('focusSize', 168) || 168) / 2; }
  function rowStartX() { return 172 + num('rowX', 0) + num('focusX', 0); }
  function belowRow(pre) { return iconPos(pre)[1] >= rowTop() + (num('tileSize', 106) || 106) / 2; }
  function aboveRow(pre) { var y = iconPos(pre)[1]; return y > 130 && y < rowTop(); }
  /* a bar button out of the bar (by its measured place) */
  function barOut(pre) {
    var b = B.box[pre];
    return !!(iconsNav() && flag(pre + 'On', false) && b && b[1] > 130 && B.refs[pre]);
  }
  function barLeftOfTabs(pre) {
    var b = B.box[pre];
    return !!(iconsNav() && flag(pre + 'On', false) && b && b[1] <= 130 &&
              b[0] + b[2] / 2 < tabsStart() && B.refs[pre]);
  }
  function barNav(pre) { return barOut(pre) || barLeftOfTabs(pre); }
  function anyLeftOfTabs(pre) { return ICON_X[pre] != null ? leftOfTabs(pre) : barLeftOfTabs(pre); }
  function iconPos(pre) {
    var b = B.box[pre];
    return ICON_X[pre] == null && b ? [b[0], b[1]] : iconScreen(pre);
  }
  function rowBeside(p) { return p[0] + 104 >= rowStartX() - 60; }
  function nearest(p, dir, skip, only, withBar) {
    var best = null, score = 1e9, list = shownIcons().filter(outOfBar);
    if (withBar) ['powerBtn', 'trophyBtn'].forEach(function (b) { if (barNav(b)) list.push(b); });
    list.forEach(function (pre) {
      if (pre === skip || (only && !only(pre))) return;
      var q = iconPos(pre), dx = q[0] - p[0], dy = q[1] - p[1];
      var along = dir === 'down' ? dy : dir === 'up' ? -dy : dir === 'right' ? dx : -dx;
      var across = dir === 'down' || dir === 'up' ? dx : dy;
      if (along < 20) return;
      if ((dir === 'left' || dir === 'right') && Math.abs(across) > along * 2) return;
      var sc = along + 2 * Math.abs(across);
      if (sc < score) { score = sc; best = pre; }
    });
    return { pre: best, score: score };
  }

  /* ---- the controller's way (keys return false when they took them) ---- */
  function pressed(e) { return !e || !e.keyEventType || e.keyEventType === 'Down'; }
  function taken(e) { return !!(e && typeof e === 'object' && e.__akTheme); }
  function take(e) { if (e && typeof e === 'object') try { e.__akTheme = true; } catch (x) {} }
  function focusIcon(pre) {
    var r = B.refs[pre];
    if (!r || typeof r.focus !== 'function') return false;
    try { r.focus(); } catch (e) { T.fail('icon focus ' + pre, e); return false; }
    T.done('to icon ' + pre);
    return true;
  }
  function focusRow() {
    var sw = B.switcherRef && B.switcherRef.current;
    if (!sw || typeof sw.focusSpace !== 'function') return false;
    try { sw.focusSpace(B.space || 'game'); } catch (e) { T.fail('row focus', e); return false; }
    T.done('to row');
    return true;
  }
  var keyCache = {};
  function iconKey(pre, dir) {
    var id = pre + dir;
    if (keyCache[id]) return keyCache[id];
    var kf = keyCache[id] = function (e) {
      if (taken(e)) return false;
      if (dir === 'right' && B.fromRow === pre) {
        take(e);
        if (pressed(e)) { B.fromRow = null; focusRow(); }
        return false;
      }
      var lot = anyLeftOfTabs(pre), p = iconPos(pre);
      var n = nearest(p, dir, pre, lot && dir === 'right' ? anyLeftOfTabs : null, true);
      if (dir === 'up' || dir === 'down') {
        var along = dir === 'down' ? rowMid() - p[1] : p[1] - rowMid();
        if (along > 20 && rowBeside(p) && (!n.pre || along < n.score)) {
          take(e);
          if (pressed(e)) focusRow();
          return false;
        }
      }
      if (n.pre && B.refs[n.pre]) {
        take(e);
        if (pressed(e)) focusIcon(n.pre);
        return false;
      }
      if (dir === 'right' && lot) return true;
      if (dir === 'right' && p[0] + 52 < rowStartX() && p[1] > 130) {
        take(e);
        if (pressed(e)) { B.fromRow = null; focusRow(); }
        return false;
      }
      if (dir === 'left' || dir === 'right') { take(e); return false; }
      if (dir === 'down') {
        /* nothing lower: down to the hub, as down on the row does */
        take(e);
        if (pressed(e) && B.hubDown && belowRow(pre) && rowBeside(p)) {
          try { B.hubDown({ keyEventType: 'Down' }); } catch (x) { T.fail('icon hub down', x); }
          var hub = B.hubLayerRef && B.hubLayerRef.current;
          if (hub && typeof hub.focus === 'function') try { hub.focus(); } catch (x2) {}
        }
        return false;
      }
      return true;
    };
    kf.__akTheme = true;
    return kf;
  }
  function withIconKeys(pre, props) {
    if (!iconsNav() || !outOfBar(pre)) return props;
    var p = copy(props);
    p.onUpKeyDown = iconKey(pre, 'up');
    p.onDownKeyDown = iconKey(pre, 'down');
    p.onLeftKeyDown = iconKey(pre, 'left');
    p.onRightKeyDown = iconKey(pre, 'right');
    p.cursorEndSFXEnabledDirection = [];
    return p;
  }
  var rowKeys = { up: typeof WeakMap === 'function' ? new WeakMap() : null,
                  down: typeof WeakMap === 'function' ? new WeakMap() : null, bare: {} };
  function rowKey(dir, orig) {
    var cache = rowKeys[dir];
    if (orig && cache && cache.has(orig)) return cache.get(orig);
    if (!orig && rowKeys.bare[dir]) return rowKeys.bare[dir];
    var f = function (e) {
      if (taken(e)) return false;
      var y = dir === 'down' ? rowTop() : rowMid();
      var only = dir === 'down' ? belowRow : aboveRow;
      var n = nearest([rowStartX(), y], dir, null, only);
      if (!n.pre) n = nearest([960, y], dir, null, only);
      if (n.pre && B.refs[n.pre]) {
        take(e);
        if (pressed(e)) focusIcon(n.pre);
        return false;
      }
      return orig ? orig.apply(this, arguments) : true;
    };
    if (orig && cache) cache.set(orig, f); else rowKeys.bare[dir] = f;
    return f;
  }
  function atFirstTile() {
    var data = B.rowData;
    if (!Array.isArray(data) || !B.selected) return false;
    for (var i = 0; i < data.length; i++)
      if (data[i] && typeof data[i].id === 'string') return data[i].id === B.selected;
    return false;
  }
  function leftCandidates() {
    var out = [];
    shownIcons().forEach(function (pre) {
      if (!outOfBar(pre)) return;
      var q = iconScreen(pre);
      out.push({ pre: pre, x: q[0] + 52, y: q[1] + 28 });
    });
    ['powerBtn', 'trophyBtn'].forEach(function (pre) {
      var b = B.box[pre];
      if (flag(pre + 'On', false) && b) out.push({ pre: pre, x: b[0] + b[2] / 2, y: b[1] + b[3] / 2 });
    });
    return out.filter(function (c) { return c.x < rowStartX() && B.refs[c.pre]; });
  }
  function rowLeftGo(e) {
    if (taken(e) || !iconsNav() || !atFirstTile()) return false;
    var best = null, score = 1e9, mid = rowMid(), sx = rowStartX();
    leftCandidates().forEach(function (c) {
      var sc = (sx - c.x) + 2 * Math.abs(c.y - mid);
      if (sc < score) { score = sc; best = c.pre; }
    });
    if (!best) return false;
    take(e);
    if (pressed(e) && focusIcon(best)) B.fromRow = best;
    return true;
  }
  var tileLeft = {};
  function tileLeftKeys(props) {
    var id = props.name, cur = props.onLeftKeyDown;
    if (cur && cur.__akLeft) return undefined;
    var orig = typeof cur === 'function' ? cur : null, c = tileLeft[id];
    if (!c || c.orig !== orig) {
      var f = function (e) {
        if (B.selected === id && rowLeftGo(e)) return false;
        return orig ? orig.apply(this, arguments) : true;
      };
      f.__akLeft = true;
      c = tileLeft[id] = { orig: orig, f: f };
    }
    var p = copy(props);
    p.onLeftKeyDown = c.f;
    return p;
  }
  /* the native ref of each focusable icon, kept for focus() */
  var refCache = typeof WeakMap === 'function' ? new WeakMap() : null, bareRefs = {};
  function keepRef(pre, orig) {
    var per = orig && refCache && (typeof orig === 'object' || typeof orig === 'function')
                  ? refCache.get(orig) : bareRefs;
    if (!per) { per = {}; refCache.set(orig, per); }
    if (per[pre]) return per[pre];
    var mine = null;
    return (per[pre] = function (inst) {
      if (inst && typeof inst.focus === 'function') B.refs[pre] = mine = inst;
      else if (!inst && mine && B.refs[pre] === mine) B.refs[pre] = mine = null;
      if (typeof orig === 'function') orig(inst);
      else if (orig && typeof orig === 'object') orig.current = inst;
    });
  }

  /* ---- icons out of the bar: the bar's copy draws nothing and hands its
     props to a copy over the Home, in a focus layer of its own ---- */
  function barProps(pre) {
    var Hidden = function (props) {
      var R = T.React;
      B.iconProps[pre] = props;
      R.useEffect(function () { T.changed('icon-' + pre); }, [props]);
      return null;
    };
    Hidden.displayName = 'AniketosBarIcon_' + pre;
    return Hidden;
  }
  var IconCopy = T.component('IconCopy', function (props) {
    var pre = props.pre, C = B.iconOrig[pre];
    if (!C) return null;
    return T.React.createElement(C, B.iconProps[pre] || {});
  }, ['icon-search', 'icon-settings', 'icon-profile']);
  function movedIcons() {
    var R = T.React, rn = T.rn, out = [];
    ORDER.forEach(function (pre) {
      if (!outOfBar(pre) || !B.iconOrig[pre] || !shown(pre)) return;
      var at = iconScreen(pre), sc = num(pre + 'Scale', 1);
      var st = { position: 'absolute', left: at[0], top: at[1] };
      if (sc > 0 && sc !== 1) st.transform = [{ scale: sc }];
      var inner = R.createElement(IconCopy, { pre: pre });
      if (T.FocusLayer) {
        inner = R.createElement(T.FocusLayer, { name: 'ak-icon-' + pre, children: inner,
          focusCustomSettings: leftOfTabs(pre)
            ? { canMoveLeft: !!nearest(at, 'left', pre, leftOfTabs).pre, canMoveRight: true,
                rightCandidate: 'space-switcher' }
            : { canMoveLeft: !!nearest(at, 'left', pre).pre,
                canMoveRight: !!nearest(at, 'right', pre).pre } });
      }
      out.push(R.createElement(rn.View, withIconKeys(pre, T.measure(pre, { key: 'ak-icon-' + pre, style: st })),
                               inner));
      T.done('icon out of the bar ' + pre + (T.FocusLayer ? ' (layer)' : ''));
    });
    return out;
  }
  function moveIcons(o) {
    if (B.moved || !o || typeof o !== 'object' || !o.Search || !o.Settings || !o.Profile) return;
    B.moved = true;
    for (var name in ICONS) {
      var pre = ICONS[name];
      B.iconOrig[pre] = o[name];
      if (!outOfBar(pre)) continue;
      var orig = o[name], swapped = barProps(pre);
      swapped.__aniketosThemeOrig = orig;
      if (T.replace(o, name, swapped)) T.done('icon left the bar ' + pre);
    }
    if (barButtons() && o.Search) {
      var search = o.Search, extras = barExtras(search);
      extras.__aniketosThemeOrig = search.__aniketosThemeOrig || search;
      if (T.replace(o, 'Search', extras)) T.done('bar buttons');
    }
  }

  /* ---- extra buttons before Search, in the bar's own row ---- */
  var TROPHY_LINK = 'pstc:browse';
  function barButtons() { return flag('powerBtnOn', false) || flag('trophyBtnOn', false) || flag('padInfoOn', false); }
  function barExtras(Search) {
    var Both = function (props) {
      var R = T.React;
      return R.createElement(R.Fragment, null,
        R.createElement(BarExtras, { key: 'ak-bar-extras', barProps: props }),
        R.createElement(Search, props));
    };
    Both.displayName = 'AniketosBarExtras';
    return Both;
  }
  var TrophyOpener = T.component('TrophyOpener', function () { return null; }, [], function () {
    B.trophyOpen = T.useLink ? T.useLink(TROPHY_LINK) : null;
  });
  function nodeOf(r) {
    var rn = T.rn;
    try { return r && rn && typeof rn.findNodeHandle === 'function' ? rn.findNodeHandle(r) : null; }
    catch (e) { return null; }
  }
  var POWER = [['rest', 'rest', 'Enter Rest Mode'], ['restart', 'restart', 'Restart PS5'],
               ['off', 'off', 'Turn Off PS5']];
  function powerPick(menu, what) {
    var m = menu && menu.current;
    try { if (m && typeof m.close === 'function') m.close(); } catch (e) {}
    T.log('power menu: ' + what);
    T.say('power', what);
  }
  /* hooks first, always the same ones (state, refs, effects) */
  var BarExtras = function (props) {
    var R = T.React, rn = T.rn;
    var tick = R.useState(0)[1];
    var powerRef = R.useRef(null), menuRef = R.useRef(null);
    var tg = R.useState(null), target = tg[0], setTarget = tg[1];
    R.useEffect(function () {
      var f = function () { tick(function (n) { return n + 1; }); };
      B.sysWait.push(f);
      if (B.sysBtn) f();
      return function () { var i = B.sysWait.indexOf(f); if (i >= 0) B.sysWait.splice(i, 1); };
    }, []);
    R.useEffect(function () {
      var h = nodeOf(powerRef.current);
      if (h != null && h !== target) setTarget(h);
    });
    try {
      return barExtrasBody(props.barProps || {}, powerRef, menuRef, target);
    } catch (e) {
      T.fail('bar buttons', e);
      return null;
    }
  };
  BarExtras.displayName = 'AniketosBarButtons';
  function barExtrasBody(props, powerRef, menuRef, target) {
    var R = T.React, rn = T.rn, Btn = B.sysBtn, out = [];
    var place = function (key, pre, child, ref) {
      var st = { left: num(pre + 'X', 0), top: num(pre + 'Y', 0) };
      var sc = num(pre + 'Scale', 1), op = num(pre + 'Opacity', 1);
      if (sc > 0 && sc !== 1) st.transform = [{ scale: sc }];
      if (op >= 0 && op < 1) st.opacity = op;
      var p = T.measure(pre, { key: key, style: st });
      var keep = p.ref;
      p.ref = function (inst) {
        if (ref) ref.current = inst;
        if (typeof keep === 'function') keep(inst);
        B.host = B.host || {};
        B.host[pre] = inst;
      };
      p.onLayout = function () { measureBar(pre); };
      return R.createElement(rn.View, p, child);
    };
    var button = function (pre, id, title, onPress) {
      var p = copy(props);
      p.iconId = id;
      p.iconIndex = 0;
      p.testID = 'ak-' + pre;
      p.title = title;
      p.onPress = onPress;
      p.key = 'ak-btn-' + pre;
      return R.createElement(Btn, p);
    };
    if (flag('powerBtnOn', false) && Btn) {
      out.push(place('ak-bar-power', 'powerBtn', button('power', iconId(str('powerBtnIcon')) || 'power',
        STR.power || 'Power', function () {
          var m = menuRef.current;
          try { if (m && typeof m.open === 'function') m.open(); else T.log('power menu: no open()'); }
          catch (e) { T.fail('power menu', e); }
        }), powerRef));
      var ps = T.rnps;
      if (ps && ps.OptionsMenuPS && ps.MenuListItemPS && ps.MenuListItemPS.Button) {
        var items = POWER.map(function (it) {
          return R.createElement(ps.MenuListItemPS.Button, { key: 'ak-power-' + it[0], disabled: false,
            label: STR[it[1]] || it[2], onPress: function () { powerPick(menuRef, it[0]); } });
        });
        out.push(R.createElement(rn.View, { key: 'ak-bar-power-menu', pointerEvents: 'box-none',
          style: { position: 'absolute', width: 0, height: 0 } },
          R.createElement(ps.OptionsMenuPS, { ref: menuRef, contextItems: items, globalItems: [],
            onRequestClose: function () {
              var m = menuRef.current;
              try { if (m && typeof m.close === 'function') m.close(); } catch (e) {}
            }, targetComponent: target })));
        T.done('power menu');
      } else T.done('power menu: no OptionsMenuPS');
    }
    if (flag('trophyBtnOn', false) && Btn) {
      if (T.useLink) out.push(R.createElement(TrophyOpener, { key: 'ak-bar-trophy-link' }));
      out.push(place('ak-bar-trophy', 'trophyBtn', button('trophy', iconId(str('trophyBtnIcon')) || 'trophies',
        STR.trophies || 'Trophies', function () {
          T.log('trophies button' + (typeof B.trophyOpen === 'function' ? '' : ' (no useLink)'));
          try { if (typeof B.trophyOpen === 'function') B.trophyOpen(); } catch (e) { T.fail('trophies', e); }
        })));
    }
    if (flag('padInfoOn', false))
      out.push(place('ak-bar-pad', 'padInfo', R.createElement(PadInfo, null)));
    if (out.length) T.done('bar buttons drawn');
    return out.length ? out : null;
  }
  function measureBar(pre) {
    var h = B.host && B.host[pre];
    if (!h || typeof h.measureInWindow !== 'function') return;
    try {
      h.measureInWindow(function (x, y, w, hh) {
        if (typeof x === 'number' && typeof y === 'number') B.box[pre] = [x, y, w || 104, hh || 56];
        fitGroup();
      });
    } catch (e) {}
  }

  /* ---- the controller and its battery (VshNMSystemShellUIPeripheralModule,
     as Zhi found it); field names looked for ---- */
  function padFind(o, depth, out) {
    if (!o || typeof o !== 'object' || depth > 5) return out;
    if (Array.isArray(o.results)) {
      var pads = o.results.filter(function (r) { return r && /controller/i.test(String(r.type || '')); });
      if (pads.length) return padFind(pads[0], depth + 1, out);
    }
    for (var k in o) {
      var v = o[k];
      if (/batt/i.test(k) && v && typeof v === 'object' && !Array.isArray(v)) {
        for (var bk in v) {
          if (typeof v[bk] === 'number' && out.level == null &&
              /level|remain|percent|capacity|value|charge/i.test(bk)) { out.level = v[bk]; out.key = k + '.' + bk; }
          else if (typeof v[bk] === 'string' && out.state == null && /state|status/i.test(bk)) out.state = v[bk];
          else if (typeof v[bk] === 'boolean' && /charg/i.test(bk) && out.charging == null) out.charging = v[bk];
        }
        continue;
      }
      if (/batt/i.test(k) && /charg/i.test(k) && out.charging == null &&
          (typeof v === 'boolean' || typeof v === 'number')) out.charging = !!v;
      else if (/batt/i.test(k) && typeof v === 'number' && out.level == null) { out.level = v; out.key = k; }
      else if (/charg/i.test(k) && out.charging == null &&
               (typeof v === 'boolean' || typeof v === 'number')) out.charging = !!v;
      else if (v && typeof v === 'object') padFind(v, depth + 1, out);
    }
    return out;
  }
  T.padFind = padFind;
  function padPercent(f) {
    if (f && typeof f.level !== 'number' && typeof f.state === 'string' && /charged|full/i.test(f.state)) return 100;
    if (!f || typeof f.level !== 'number' || f.level < 0) return null;
    var v = f.level;
    if (v <= 10 && !/percent|pct/i.test(f.key || '')) v = v * 10;
    return Math.max(0, Math.min(100, Math.round(v)));
  }
  T.padPercent = padPercent;
  function padRead(cb) {
    var nm = T.rn && T.rn.NativeModules, m = nm && nm.VshNMSystemShellUIPeripheralModule;
    if (!m) { T.done('controller: no peripheral module'); return cb(null); }
    var uid = B.userId, calls = [];
    if (typeof uid === 'number') {
      if (typeof m.GetUserAssignedPeripheralInfoList === 'function')
        calls.push(['assigned', function () { return m.GetUserAssignedPeripheralInfoList({ userId: uid }); }]);
      if (typeof m.GetDisconnectablePeripheralInfoList === 'function')
        calls.push(['disconnectable', function () { return m.GetDisconnectablePeripheralInfoList({ userId: uid }); }]);
    }
    var i = 0;
    var next = function () {
      if (i >= calls.length) return cb(null);
      var c = calls[i++];
      var got = function (r) {
        if (typeof r === 'string') { try { r = JSON.parse(r); } catch (e) {} }
        var f = padFind(r, 0, {});
        var st = typeof f.state === 'string' ? f.state : '';
        var charging = f.charging != null ? !!f.charging : /charging/i.test(st);
        if (padPercent(f) == null && !st) return next();
        cb({ pct: padPercent(f), charging: charging });
      };
      try {
        var r = c[1]();
        if (r && typeof r.then === 'function') r.then(got, function () { next(); });
        else got(r);
      } catch (e) { next(); }
    };
    next();
  }
  function batteryIcon(b) {
    if (b.pct == null) return b.charging ? 'battery_charging' : 'battery_unknown';
    if (b.charging) return b.pct >= 100 ? 'battery_full_charged' : 'battery_charging';
    return b.pct >= 67 ? 'battery_full' : b.pct >= 34 ? 'battery_half' : b.pct >= 10 ? 'battery_low' : 'battery_empty';
  }
  T.batteryIcon = batteryIcon;
  function padFill(bat) {
    var white = T.color(str('padInfoColor')) || '#ffffff';
    if (!bat || bat.charging || bat.pct == null || bat.pct >= 100) return { frac: 1, color: white, bolt: !!(bat && bat.charging) };
    var p = bat.pct;
    if (p >= 75) return { frac: 0.75, color: white };
    if (p >= 50) return { frac: 0.5, color: white };
    if (p >= 25) return { frac: 0.25, color: '#ffd23f' };
    return { frac: 0.125, color: T.color(str('padInfoLowColor')) || '#ff5050' };
  }
  T.padFill = padFill;
  var PadInfo = function () {
    var R = T.React;
    var st = R.useState(B.pad), bat = st[0], setBat = st[1];
    R.useEffect(function () {
      var live = true, early = 0, te = 0;
      var read = function () {
        padRead(function (b) {
          if (!live) return;
          if (!b && early++ < 5) te = setTimeout(read, 3000);
          B.pad = b;
          setBat(b);
        });
      };
      var t0 = setTimeout(read, 300), t = setInterval(read, 5000);
      return function () { live = false; clearTimeout(t0); clearTimeout(te); clearInterval(t); };
    }, []);
    try { return padBody(bat); } catch (e) { T.fail('controller', e); return null; }
  };
  PadInfo.displayName = 'AniketosPadInfo';
  function padBody(bat) {
    var R = T.React, rn = T.rn;
    var size = num('padInfoSize', 0) > 0 ? num('padInfoSize', 0) : num('iconSize', 0) > 0 ? num('iconSize', 0) : 38;
    var col = T.color(str('padInfoColor')) || '#ffffff', mode = str('padInfoBattery') || 'both';
    var low = T.color(str('padInfoLowColor')) || '#ff5050';
    var bcol = bat && bat.charging ? '#3ad04a' : bat && bat.pct != null && bat.pct <= 20 ? low : col;
    var padIcon = str('padInfoIcon') || 'ps5_wireless_controller';
    var row = { flexDirection: 'row', alignItems: 'center', height: 56, paddingLeft: 16, paddingRight: 16 };
    var kids = [];
    if (mode === 'inside') {
      var f = padFill(bat), h = Math.round(size * f.frac), inside = [];
      if (f.frac < 1)
        inside.push(R.createElement(rn.View, { key: 'empty', style: { position: 'absolute', left: 0, top: 0, opacity: 0.3 } },
                                    icon(padIcon, size, col, 'i')));
      inside.push(R.createElement(rn.View, { key: 'fill', style: { position: 'absolute', left: 0, bottom: 0,
          width: size, height: h, overflow: 'hidden' } },
        R.createElement(rn.View, { style: { position: 'absolute', left: 0, bottom: 0, width: size, height: size } },
                        icon(padIcon, size, f.color, 'i'))));
      if (f.bolt) {
        var bs = Math.round(size * 0.6);
        inside.push(R.createElement(rn.View, { key: 'bolt', style: { position: 'absolute',
            left: Math.round((size - bs) / 2), top: Math.round((size - bs) / 2) } },
          icon('battery_charging', bs, '#3ad04a', 'b')));
      }
      kids.push(R.createElement(rn.View, { key: 'pad', style: { width: size, height: size } }, inside));
      T.done('controller (battery inside)');
      return R.createElement(rn.View, { pointerEvents: 'none', style: row }, kids);
    }
    kids.push(R.createElement(rn.View, { key: 'pad' }, icon(padIcon, size, T.color(str('padInfoColor')), 'i')));
    if (mode !== 'text') {
      var bsz = Math.round(size * 0.8);
      kids.push(R.createElement(rn.View, { key: 'bat', style: { marginLeft: 8, width: bsz, height: bsz } },
                                bat ? icon(batteryIcon(bat), bsz, bcol, 'b') : null));
    }
    if (mode !== 'icon') {
      /* a size from the table, or none (never a raw size) */
      var px = T.fontSize(num('padInfoFontSize', 24) || 24), ts = { color: bcol };
      if (px) ts.fontSize = px;
      kids.push(R.createElement(rn.View, { key: 'pct', style: { marginLeft: 6, width: Math.round((px || 24) * 2.7) } },
        bat && bat.pct != null ? R.createElement(rn.Text, { numberOfLines: 1, style: ts }, bat.pct + '%') : null));
    }
    T.done('controller');
    return R.createElement(rn.View, { pointerEvents: 'none', style: row }, kids);
  }

  /* ---- tab icons and the tabs group ---- */
  /* Themes r3: only the console's own tabs; a custom tab ('aniketos-...')
     takes the icon of its slot, and keeps its text while that is empty */
  var TAB_KEY = { game: 'tabsGameIcon', media: 'tabsMediaIcon' };
  var TAB_STOCK = { game: 'game', media: 'music_and_video' };
  function tabKey(sid) {
    if (TAB_KEY[sid]) return TAB_KEY[sid];
    var c = globalThis.__aniketosConfig, tabs = c && Array.isArray(c.tabs) ? c.tabs : [];
    for (var i = 0; i < tabs.length; i++)
      if (tabs[i] && tabs[i].id === sid && typeof tabs[i].slot === 'number')
        return 'aniketos_tabsCustom' + (tabs[i].slot + 1) + 'Icon';
    return '';
  }
  function tabIcons(props) {
    var sid = props.name.slice('space-switcher-'.length);
    var key = tabKey(sid);
    if (!key || !(str(key) || TAB_STOCK[sid])) return undefined;
    var kids = Array.isArray(props.children) ? props.children : [props.children];
    var at = -1;
    for (var i = 0; i < kids.length; i++) {
      var k = kids[i];
      if (!k || !k.props) continue;
      if (k.key === 'ak-tab-icon') return undefined;
      if (Array.isArray(k.props.style) && (k.key === 'ak-tab-text' || kids.length === 1)) at = i;
    }
    if (at < 0 || !T.React.cloneElement) return undefined;
    var text = kids[at], sel = !text.props.style[1];
    var v = str(key) || TAB_STOCK[sid];
    var size = Math.max(8, num('tabsIconSize', 48));
    var color = (sel && flag('tabsPillOn', false) && T.color(str('tabsPillTextColor'))) ||
                T.color(str('tabsColor')) || '#ffffff';
    var el = icon(v, size, color);
    if (!el) return undefined;
    var op = sel ? 1 : num('tabsInactiveOpacity', 0.6);
    var out = kids.slice();
    out.splice(at, 1,
      T.React.createElement(T.rn.View, { key: 'ak-tab-icon', pointerEvents: 'none', focusable: false,
                                          style: { width: size, height: size, opacity: op } }, el),
      T.React.cloneElement(text, { key: 'ak-tab-text',
                                   style: text.props.style.concat([{ position: 'absolute', opacity: 0 }]) }));
    var p = copy(props);
    p.children = out;
    T.done('tab icons');
    return p;
  }
  /* Themes r3: the group never runs under the bar's buttons on its right.
     Its box and theirs are measured; when they meet, the group is scaled
     down (kept at its left edge) until it fits. */
  var GREF = typeof WeakMap === 'function' ? new WeakMap() : null;
  function groupRef(prev) {
    var keyed = prev && GREF && (typeof prev === 'object' || typeof prev === 'function');
    var fn = keyed ? GREF.get(prev) : !prev ? B.gRefNone : null;
    if (fn) return fn;
    fn = function (inst) {
      if (inst && typeof inst.measureInWindow === 'function') B.gInst = inst;
      if (typeof prev === 'function') prev(inst);
      else if (prev && typeof prev === 'object') prev.current = inst;
    };
    if (keyed) GREF.set(prev, fn);
    else if (!prev) B.gRefNone = fn;
    return fn;
  }
  function groupLayout(prev) {
    return function (e) {
      if (typeof prev === 'function') prev(e);
      var l = e && e.nativeEvent && e.nativeEvent.layout, inst = B.gInst;
      if (l && l.width > 0) B.gW = l.width;   /* the layout width: not scaled */
      try {
        if (inst) inst.measureInWindow(function (x, y, w, h) {
          if (typeof x !== 'number') return;
          B.gX = x;
          /* round 4 (review r3 #2): its height, so only buttons beside it count */
          if (typeof y === 'number' && h > 0) { B.gY = y; B.gH = h; }
          if (!(B.gW > 0) && w > 0 && !(B.fitK < 1)) B.gW = w;
          fitGroup();
        });
      } catch (err) {}
    };
  }
  function fitTransform() {
    var k = B.fitK;
    return k < 1 ? [{ translateX: -Math.round(B.gW * (1 - k) / 2) }, { scale: k }] : [];
  }
  function fitGroup() {
    var x = B.gX, w = B.gW, right = Infinity;
    if (!flag('tabsGroup', false) || typeof x !== 'number' || !(w > 0)) return;
    for (var pre in B.box) {
      var b = B.box[pre];
      var beside = !(B.gH > 0) || (b && b[1] < B.gY + B.gH && b[1] + b[3] > B.gY);
      if (b && beside && b[0] > x && b[0] < right) right = b[0];
    }
    /* shortcut: never below half size, a bar that full still overlaps; move the
       bar buttons instead if a console ever needs less than half */
    var k = right === Infinity ? 1
          : Math.floor(Math.max(0.5, Math.min(1, (right - num('tabsGroupPadding', 16) - x) / w)) * 100) / 100;
    if (k === (B.fitK || 1)) return;
    B.fitK = k;
    try {
      if (B.gInst && typeof B.gInst.setNativeProps === 'function')
        B.gInst.setNativeProps({ style: { transform: fitTransform() } });
    } catch (e) {}
    T.log('tabs group: scale ' + k + ' (group x=' + Math.round(x) + ' w=' + Math.round(w) +
          ', bar buttons from x=' + (right === Infinity ? '-' : Math.round(right)) + ')');
  }
  function groupHooks(props, p) {
    p.ref = groupRef(props.ref);
    p.onLayout = groupLayout(props.onLayout);
    if (B.fitK < 1) p.style = [p.style, { transform: fitTransform() }];
    return p;
  }
  function tabsGroup(props) {
    var R = T.React, rn = T.rn;
    var kids = Array.isArray(props.children) ? props.children.slice()
             : props.children != null ? [props.children] : [];
    for (var j = 0; j < kids.length; j++) {
      var kk = kids[j] && kids[j].key;
      /* the inner pass (same children): measured, not dressed twice */
      if (typeof kk === 'string' && kk.indexOf('ak-group-') === 0) return groupHooks(props, copy(props));
    }
    if (kids.length === 1 && Array.isArray(kids[0])) kids = kids[0].slice();
    var size = num('tabsGroupIconSize', 40), gap = num('tabsGroupIconGap', 16);
    var op = num('tabsGroupIconOpacity', 1), color = T.color(str('tabsGroupIconColor'));
    var side = function (v, key, st, box) {
      var el = icon(v, size, color);
      if (!el) return null;
      st.width = size; st.height = size; st.opacity = op;
      /* round 5: the badge's box for the editor */
      return R.createElement(rn.View, T.measure(box, { key: key, pointerEvents: 'none',
                                                       focusable: false, style: st }), el);
    };
    var out = [];
    if (flag('tabsGroupBgOn', true) && T.color(str('tabsGroupBg')))
      out.push(R.createElement(rn.View, { key: 'ak-group-bg', pointerEvents: 'none', focusable: false,
        style: { position: 'absolute', left: 0, top: 0, right: 0, bottom: 0,
                 borderRadius: num('tabsGroupCorners', 36), backgroundColor: str('tabsGroupBg'),
                 opacity: num('tabsGroupBgOpacity', 0.5) } }));
    var left = side(str('tabsGroupLeft') || 'l1', 'ak-group-left', { marginRight: gap }, 'groupL1');
    var right = side(str('tabsGroupRight') || 'r1', 'ak-group-right', { marginLeft: gap }, 'groupR1');
    if (left) out.push(left);
    out = out.concat(kids);
    if (right) out.push(right);
    var h = num('tabsGroupHeight', 72), pad = num('tabsGroupPadding', 16);
    var p = copy(props);
    p.children = out;
    p.style = [props.style, { flex: 0, height: h, marginTop: Math.round((126 - h) / 2),
                              alignSelf: 'flex-start', paddingLeft: pad, paddingRight: pad }];
    T.done('tabs group');
    return groupHooks(props, p);
  }

  /* ---- the focus layers: the row's way up, the tabs' way down and left ---- */
  function rowLayer(props) {
    var f = props.focusCustomSettings;
    if (!iconsNav() || typeof f.upCandidate !== 'string' ||
        f.upCandidate.indexOf('space-switcher-') !== 0 || !T.FocusLayer)
      return undefined;
    B.space = f.upCandidate.slice('space-switcher-'.length) || 'game';
    var n = nearest([rowStartX(), rowMid()], 'up', null, aboveRow);
    if (!n.pre) return undefined;
    var g = copy(f);
    g.upCandidate = 'ak-icon-' + n.pre;
    var p = copy(props);
    p.focusCustomSettings = g;
    T.done('row up to ' + n.pre);
    return p;
  }
  function topLayers(props) {
    var f = props.focusCustomSettings;
    var which = f.rightCandidate === 'home-system' ? 'tabs' : props.name === 'home-system' ? 'bar' : null;
    if (!which || !iconsNav()) return undefined;
    var before = f.downCandidate, g = null;
    if (typeof before === 'string' && before) B.selected = before;
    if (typeof before !== 'string' || before === '') {
      g = copy(f);
      g.downCandidate = 'experience-switcher-' + (B.space || 'game');
    }
    if (which === 'tabs' && T.FocusLayer) {
      var left = null;
      shownIcons().forEach(function (pre) {
        if (outOfBar(pre) && leftOfTabs(pre) && (!left || iconScreen(pre)[0] > iconScreen(left)[0])) left = pre;
      });
      if (left) {
        g = g || copy(f);
        g.canMoveLeft = true;
        g.leftCandidate = 'ak-icon-' + left;
      }
    }
    if (!g) return undefined;
    var p = copy(props);
    p.focusCustomSettings = g;
    return p;
  }
  function seeRow(props) {
    var isRow = 'LazyTileOptionsMenu' in props && typeof props.onDownKeyDown === 'function';
    if (!isRow || !iconsNav()) return undefined;
    if (props.ref) B.switcherRef = props.ref;
    var below = shownIcons().filter(outOfBar).some(belowRow);
    var above = shownIcons().filter(outOfBar).some(aboveRow);
    var p = copy(props);
    if (!props.onDownKeyDown.__akTheme) B.hubDown = props.onDownKeyDown;
    if (below) { p.onDownKeyDown = rowKey('down', props.onDownKeyDown); p.onDownKeyDown.__akTheme = true; }
    if (above) p.onUpKeyDown = rowKey('up', typeof props.onUpKeyDown === 'function' ? props.onUpKeyDown : null);
    p.onLeftKeyDown = (function (orig) {
      return function (e) { if (rowLeftGo(e)) return false; return orig ? orig.apply(this, arguments) : true; };
    })(typeof props.onLeftKeyDown === 'function' ? props.onLeftKeyDown : null);
    T.done('row keys');
    return p;
  }

  /* ---- the hooks ---- */
  var NAV = false;
  /* an icon drawn out of the bar (moved off it, or detached: also with
     iconsNav off, Zhi's old way: its own layer, no keys of ours) */
  function needNav() {
    return ORDER.some(function (pre) { return shown(pre) && outOfBar(pre); });
  }
  function element(type, props) {
    var id = props.testID;
    /* the user, for the controller's battery */
    if (typeof props.userId === 'number' && props.userId > 0) B.userId = props.userId;
    if (id === 'system-search' || id === 'system-settings') {
      if (!B.sysBtn && type && typeof type !== 'string') {
        B.sysBtn = type;
        var w = B.sysWait.slice();
        setTimeout(function () { w.forEach(function (f) { try { f(); } catch (e) {} }); }, 0);
      }
      var pre = id === 'system-search' ? 'search' : 'settings';
      var v = str(pre + 'Icon');
      if (v && 'iconId' in props && !isPicture(v)) {
        var p = copy(props);
        p.iconId = iconId(v);
        T.done('icon ' + pre);
        return p;
      }
      return undefined;
    }
    if (!NAV) return undefined;
    /* the bar's Button (search / settings / our power and trophies) */
    if (props.iconSize && props.icon != null && 'legacy' in props && typeof props.onFocus === 'function') {
      var bpre = flag('powerBtnOn', false) && props.icon === (iconId(str('powerBtnIcon')) || 'power') ? 'powerBtn'
               : flag('trophyBtnOn', false) && props.icon === (iconId(str('trophyBtnIcon')) || 'trophies') ? 'trophyBtn'
               : props.icon === iconId(str('searchIcon') || 'search') ? 'search'
               : props.icon === iconId(str('settingsIcon') || 'settings') ? 'settings' : null;
      if (!bpre) return undefined;
      var q = copy(props);
      q.ref = keepRef(bpre, props.ref);
      if (ICON_X[bpre]) return withIconKeys(bpre, q);
      ['up', 'down', 'left', 'right'].forEach(function (d) {
        var n = 'on' + cap(d) + 'KeyDown', orig = typeof props[n] === 'function' ? props[n] : null;
        q[n] = function (e) {
          if (!taken(e) && barNav(bpre)) return iconKey(bpre, d).apply(this, arguments);
          return orig ? orig.apply(this, arguments) : true;
        };
      });
      return q;
    }
    /* the profile: focusStyle 'rectangle' around the Avatar {isMe: true} */
    if (props.focusStyle === 'rectangle' && typeof props.onFocus === 'function') {
      var ch = props.children, av = ch && ch.props && ch.props.children;
      if (av && av.props && av.props.isMe === true) {
        var r = copy(props);
        r.ref = keepRef('profile', props.ref);
        return withIconKeys('profile', r);
      }
      return undefined;
    }
    if (props.testID === 'experience-switcher-focus-layer' && props.ref) B.hubLayerRef = props.ref;
    if (props.focusCustomSettings && typeof props.focusCustomSettings === 'object')
      return rowLayer(props) || topLayers(props);
    if ('LazyTileOptionsMenu' in props) return seeRow(props);
    if ('selectedItem' in props && typeof props.renderItem === 'function' && Array.isArray(props.data)) {
      B.rowData = props.data;
      if (typeof props.selectedItem === 'string') B.selected = props.selectedItem;
      return undefined;
    }
    if (props.focusable === true && typeof props.name === 'string' &&
        (/^[A-Z]{4}\d{5}$/.test(props.name) || props.name.indexOf('AKFLD') === 0))
      return tileLeftKeys(props);
    return undefined;
  }
  function render(type, props, make) {
    if (typeof props.name !== 'string') return undefined;
    var p;
    if (flag('tabsIconsOn', false) && props.focusable === true && props.name.indexOf('space-switcher-') === 0)
      p = tabIcons(props);
    else if (flag('tabsGroup', false) && props.name === 'space-switcher')
      p = tabsGroup(props);
    return p ? make(type, p) : undefined;
  }
  function onModule(exp) {
    if (!exp || typeof exp !== 'object') return;
    if (NAV || barButtons()) moveIcons(exp);
  }
  NAV = needNav();
  if (NAV)
    T.front('ak-moved-icons', function () {
      var out = movedIcons();
      return out.length ? T.React.createElement(T.rn.View, { key: 'ak-moved-icons', pointerEvents: 'box-none',
        style: { position: 'absolute', left: 0, top: 0, width: 1920, height: 1080 } }, out) : null;
    });
  var looks = flag('tabsIconsOn', false) || flag('tabsGroup', false);
  var icons = !!(str('searchIcon') || str('settingsIcon'));
  var any = NAV || barButtons() || looks || icons;
  T.register({ name: 'bar', apps: ['home'], module: any ? onModule : undefined,
               element: NAV || barButtons() || icons ? element : undefined,
               render: looks ? render : undefined,
               ready: function () {
                 if (any) T.log('bar: ' + [NAV ? 'moved icons' : '', barButtons() ? 'buttons' : '',
                                            looks ? 'tab looks' : '', icons ? 'icons' : '']
                                           .filter(function (x) { return x; }).join(', '));
               } });
})();)JS"
