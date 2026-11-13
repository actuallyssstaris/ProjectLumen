/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* The Home theme module (themes contract, sections 4.5 and 4.6): Zhi's Home
 * look from theme.js (rowConstants, styles, hookAnimations, springs,
 * topConstants, edgeFade, strandTune, tabsAlignLayer, tabPill, hookAtom,
 * hookSelected, rowLimit, the jsx parts for icons, names and fonts), driven
 * by the theme's values in T.V and registered on the theme runtime
 * (theme_runtime_js.inc).
 *
 * Changed for AniketosHEN:
 * - round 2: this module finds the Home's root view for the runtime's front
 *   layer (folders, moved icons), reports the measured boxes of its
 *   elements (T.measure, contract r2 6.2) and leaves an icon that the bar
 *   module draws out of the bar (theme_bar_js.inc) alone; folders, covers,
 *   game order and the top-bar extras are the modules of
 *   theme_folders_js.inc, theme_tiles_js.inc and theme_bar_js.inc;
 * - no new React elements here: only constants, style objects and props of the
 *   elements Home already draws, or an element hidden. So the tab pill is the
 *   tab's own background, a moved top icon is its own View moved (left/top,
 *   scale), and the own clock is our dressed stock clock moved to
 *   ownClockX/Y/Width/Align (its text, colours and sizes are our clock's,
 *   set natively);
 * - a field acts only when it differs from the PS5's own look (PS5 below),
 *   so a theme with stock values leaves Home exactly as it is;
 * - no focus shapes, vertical tiles, folders, row window or layers;
 * - row filters spare our web tiles (__aniketos.isHostTile);
 * - round 4: the element hook is always on in a themed Home: it reports the
 *   row as Home draws it (ANIKETOS:theme|tile and |focus, from the strand's
 *   own data), the measured boxes (also the bar's right group, our bar icon
 *   and the strand) and which custom tabs Home's own script went in with
 *   (|home); the looks still act only when a field needs them;
 * - round 5: also in a Home without a theme (T.measureOnly: no look, only
 *   the reports); the boxes of the focused tile and its neighbours (the
 *   carousel's selectedN views) and of the row's focus container; the
 *   background art from Home's own background cache (the bundle's Cached
 *   list, findBy wrapped); the tab glyphs, text sizes, the theme values the
 *   row used and Home's stock sizes in the |home line; row reports at most
 *   once a second (no lifetime cap);
 * - everything is found by export shape, style keys, testID or name; a shape
 *   that is missing (5.50 has no carousel styles and no JSX runtime) leaves
 *   that part stock.
 *
 * Plain ES5, ASCII only. */
R"JS((function () {
  var T = globalThis.__aniketosThemeRT;
  if (!T || T.app !== 'home' || typeof T.register !== 'function') return;
  var V = T.V;
  /* The PS5's own look of every field this module applies (Zhi's stock
     values, except tabsSameWeight: the PS5 draws the other tabs in normal
     weight). */
  var PS5 = {
    tileSize: 106, focusSize: 168, tileCorners: 16, rowOffsetY: 0,
    focusX: 0, focusY: 0, fixDetails: true, hubOffset: 0, rowSpeed: 1,
    rowMaxGames: 12, rowX: 0, rowGapAfter: 0, rowGapBefore: 0,
    rowTileGap: 8, animationSpeed: 1, tileEdgeFade: false,
    tileEdgeFadeLeft: 250, tileEdgeFadeRight: 450, tileEdgeFadeInset: 0,
    tileEdgeFadeMin: 0, tileEdgeFadeFocused: false,
    tabsAlign: '', tabsWidth: 1752, tabsX: 0, tabsY: 0, tabsSpacing: 64,
    tabsFontSize: 0, tabsInactiveOpacity: 0.6, tabsSameWeight: false,
    tabsColor: '', tabsFontStyle: '', tabsPillOn: false,
    tabsPillColor: '#ffffff', tabsPillOpacity: 0.18, tabsPillCorners: 30,
    tabsPillPadX: 24, tabsPillPadY: 6, tabsPillBorderColor: '#ffffff',
    tabsPillBorderWidth: 0, tabsPillTextColor: '',
    tileNameX: 0, tileNameY: 0, tileNameScale: 1, tileNameColor: '',
    tileNameFontStyle: '', hidePS5Icon: false,
    iconsX: 0, iconsY: 0, iconSize: 0, searchX: 0, searchY: 0,
    settingsX: 0, settingsY: 0, profileX: 0, profileY: 0, searchScale: 1,
    settingsScale: 1, profileScale: 1, hideIconLabels: false,
    clockGap: 0, clockX: 0, clockY: 0, clockFontSize: 0, clockColor: '',
    clockFontStyle: '', ownClock: false, ownClockX: 1560, ownClockY: 30,
    ownClockWidth: 280, ownClockAlign: 'right', ownClockFontStyle: '',
    hideStore: false, hideAllApps: false, hideGallery: false,
    hideTileName: false, hideTabs: false, hideSearch: false,
    hideSettings: false, hideProfile: false, hideClock: false,
    hideTiles: '', fontStyle: '', textShadow: 0
  };
  function val(k) { return V[k] !== undefined && V[k] !== null ? V[k] : PS5[k]; }
  function changed(k) {
    return V[k] !== undefined && V[k] !== null && V[k] !== PS5[k];
  }
  function num(k) {
    var n = Number(val(k));
    return isFinite(n) ? n : Number(PS5[k]) || 0;
  }
  function on(k) { return val(k) === true; }
  function str(k) { var s = val(k); return typeof s === 'string' ? s : ''; }
  function copy(props) {
    var p = {};
    for (var k in props) p[k] = props[k];
    return p;
  }
  function keep(style) { return style === undefined ? [] : [style]; }
  function setExport(exp, key, value) {
    if (exp[key] !== value) T.replace(exp, key, value);
  }
  /* state: styles seen, measurements */
  var H = { minScale: 0, hubMargin: null, tabText: [], clockWrap: [], rowWrap: [],
            sysWrap: [], strandWrap: [], focusWrap: [], slots: [],
            tabFontStock: 0, clockFont: 0, stockTile: 0, stockFocus: 0,
            filtered: typeof WeakMap === 'function' ? new WeakMap() : null,
            titleBase: typeof WeakMap === 'function' ? new WeakMap() : null };

  /* ---- web tiles of ours are never filtered (home_inject_js.inc) ---- */
  function hostTile(id) {
    var A = globalThis.__aniketos;
    try { return !!(A && typeof A.isHostTile === 'function' && A.isHostTile(id)); }
    catch (e) { return false; }
  }

  /* ---- the row's constants (module with EXPERIENCE_SIZE ...): Zhi's
     rowConstants without the vertical and focus-shape maths ---- */
  function rowConstants(exp) {
    if (H.constants || typeof exp.EXPERIENCE_SIZE !== 'number' ||
        typeof exp.SCALED_EXP_SIZE !== 'number' ||
        typeof exp.MINIMIZED_EXP_MARGIN_TOP !== 'number')
      return;
    H.constants = true;
    H.stockTile = exp.EXPERIENCE_SIZE;   /* round 5: Home's own sizes, for the editor */
    H.stockFocus = exp.SCALED_EXP_SIZE;
    if (typeof exp.MINIMIZED_EXP_SCALE === 'number')
      H.minScale = exp.MINIMIZED_EXP_SCALE;
    if (!(changed('tileSize') || changed('focusSize') ||
          changed('tileCorners') || changed('rowOffsetY') ||
          changed('hubOffset') || changed('rowX')))
      return;
    var tile = num('tileSize'), focus = num('focusSize');
    if (!(tile > 0) || !(focus > 0)) return;
    var stockFocus = exp.SCALED_EXP_SIZE, stockTile = exp.EXPERIENCE_SIZE;
    var vhc = typeof exp.VERTICAL_HEIGHT_CHANGE === 'number';
    /* the margin Home gives the hub/library page keeps the stock one */
    if (vhc) H.hubMargin = exp.SCALED_EXP_SIZE - exp.VERTICAL_HEIGHT_CHANGE;
    if (num('rowX') && typeof exp.SCALED_EXP_MARGIN_LEFT === 'number')
      setExport(exp, 'SCALED_EXP_MARGIN_LEFT', exp.SCALED_EXP_MARGIN_LEFT + num('rowX'));
    setExport(exp, 'EXPERIENCE_SIZE', tile);
    setExport(exp, 'SCALED_EXP_SIZE', focus);
    setExport(exp, 'EXPERIENCE_SCALE', focus / tile);
    setExport(exp, 'BORDER_RADIUS', num('tileCorners'));
    /* the small tile of the details view keeps its stock size */
    if (typeof exp.MINIMIZED_EXP_SIZE === 'number')
      setExport(exp, 'MINIMIZED_EXP_SCALE', exp.MINIMIZED_EXP_SIZE / focus);
    if (typeof exp.MINIMIZED_EXP_SCALE === 'number')
      H.minScale = exp.MINIMIZED_EXP_SCALE;
    if (on('fixDetails') && vhc) {
      /* the details view's maths assume the stock row height and place */
      var dy = num('rowOffsetY');
      setExport(exp, 'MINIMIZED_EXP_MARGIN_TOP', exp.MINIMIZED_EXP_MARGIN_TOP - dy);
      setExport(exp, 'VERTICAL_HEIGHT_CHANGE', exp.VERTICAL_HEIGHT_CHANGE + dy +
                (focus - stockFocus) + (focus - tile) - (stockFocus - stockTile));
    }
    if (num('hubOffset') && vhc)
      setExport(exp, 'VERTICAL_HEIGHT_CHANGE', exp.VERTICAL_HEIGHT_CHANGE + num('hubOffset'));
    T.done('row constants');
  }
  /* ---- the top icons' size (SYSTEM_ICON_SIZE 56, 48 without glance) ---- */
  function topConstants(exp) {
    if (H.iconSize || !(num('iconSize') > 0) ||
        typeof exp.SYSTEM_ICON_SIZE !== 'number' ||
        typeof exp.SYSTEM_ICON_SIZE_NO_GLANCE !== 'number')
      return;
    H.iconSize = true;
    var stock = exp.SYSTEM_ICON_SIZE;
    setExport(exp, 'SYSTEM_ICON_SIZE', num('iconSize'));
    setExport(exp, 'SYSTEM_ICON_SIZE_NO_GLANCE',
              Math.round(exp.SYSTEM_ICON_SIZE_NO_GLANCE * num('iconSize') / stock));
    T.done('icon size');
  }
  /* ---- shared springs follow animationSpeed ---- */
  function springs(exp) {
    var v = num('animationSpeed');
    if (H.springs || !(v > 0) || v === 1 || !exp.SPRING_OPTIONS_SLOW ||
        typeof exp.SPRING_OPTIONS_SLOW.stiffness !== 'number')
      return;
    H.springs = true;
    ['SPRING_OPTIONS_SLOW', 'SPRING_OPTIONS_SLOWER', 'SPRING_OPTIONS_FAST',
     'SPRING_OPTIONS_FASTER'].forEach(function (k) {
      var o = exp[k];
      if (!o || typeof o.stiffness !== 'number') return;
      o.stiffness = o.stiffness * v * v;
      if (typeof o.damping === 'number') o.damping = o.damping * v;
    });
    T.done('springs');
  }
  /* ---- row slide (Animated.spring of the row: stiffness 256, damping 21,
     mass 0.1) and durations (Animated.timing). A spring or timing started
     again less than 350 ms after the previous one (fast presses) keeps the
     stock config, as Zhi's rowFastRepeat does by default. ---- */
  var REPEAT_MS = 350;
  function repeated(val, mark) {
    if (!val || typeof val !== 'object') return false;
    var now = Date.now();
    var r = typeof val[mark] === 'number' && now - val[mark] < REPEAT_MS;
    try { val[mark] = now; } catch (e) {}
    return r;
  }
  function hookAnimations(rn) {
    var A = rn && rn.Animated;
    if (H.animations || !A) return;
    H.animations = true;
    var v = num('rowSpeed') > 0 ? num('rowSpeed') : 1;
    if (v !== 1 && typeof A.spring === 'function' && !A.spring.__aniketosTheme) {
      var spring = A.spring;
      var s = function (value, c) {
        if (c && c.stiffness === 256 && c.damping === 21 && c.mass === 0.1 &&
            !repeated(value, '__akThemeS')) {
          var o = copy(c);
          o.stiffness = c.stiffness * v * v;
          o.damping = c.damping * v;
          c = o;
        }
        return spring.call(this, value, c);
      };
      s.__aniketosTheme = true;
      if (T.replace(A, 'spring', s)) T.done('row speed');
    }
    var t = num('animationSpeed');
    if (t > 0 && t !== 1 && typeof A.timing === 'function' && !A.timing.__aniketosTheme) {
      var timing = A.timing;
      var f = function (value, c) {
        if (c && typeof c.duration === 'number' &&
            !(t < 1 && repeated(value, '__akThemeD'))) {
          var o = copy(c);
          o.duration = c.duration / t;
          if (typeof c.delay === 'number') o.delay = c.delay / t;
          c = o;
        }
        return timing.call(this, value, c);
      };
      f.__aniketosTheme = true;
      if (T.replace(A, 'timing', f)) T.done('animation speed');
    }
  }

  /* ---- hidden tiles: the row's list as Home reads it (jotai useAtomValue
     of the bundled jotai/utils) without them; a copy per list, so React
     sees the same list on every render ---- */
  var STORE = 'NPXS40047';
  function removedIds() {
    if (H.removed !== undefined) return H.removed;
    var ids = {}, any = false;
    if (on('hideStore')) { ids[STORE] = true; any = true; }
    if (on('hideAllApps')) { ids.NPXS40056 = true; any = true; }
    if (on('hideGallery')) { ids.NPXS40075 = true; any = true; }
    str('hideTiles').split(',').forEach(function (t) {
      t = t.replace(/^\s+|\s+$/g, '');
      if (t) { ids[t] = true; any = true; }
    });
    H.removed = any ? ids : null;
    return H.removed;
  }
  function gone(e, ids) {
    return !!e && typeof e.id === 'string' && ids[e.id] && !hostTile(e.id);
  }
  function filterRow(list) {
    var ids = removedIds();
    if (!ids || !Array.isArray(list) || !list.length || !list[0] ||
        typeof list[0].id !== 'string')
      return list;
    var cached = H.filtered && H.filtered.get(list);
    if (cached) return cached;
    var has = false;
    for (var i = 0; i < list.length; i++) if (gone(list[i], ids)) { has = true; break; }
    if (!has) return list;
    var out = list.filter(function (e) { return !gone(e, ids); });
    if (H.filtered) H.filtered.set(list, out);
    T.done('hidden tiles');
    return out;
  }
  function hookAtom(exp) {
    if (H.atom || typeof exp.useAtomValue !== 'function' ||
        typeof exp.atomFamily !== 'function' || exp.useAtomValue.__aniketosTheme ||
        !removedIds())
      return;
    var original = exp.useAtomValue;
    var swapped = function () {
      var v = original.apply(this, arguments);
      try { return filterRow(v); } catch (e) { T.fail('hidden tiles', e); }
      return v;
    };
    swapped.__aniketosTheme = true;
    if (T.replace(exp, 'useAtomValue', swapped)) { H.atom = true; T.done('useAtomValue'); }
  }
  /* the selected tile is looked for in a list without the hidden tiles */
  function hookSelected(exp) {
    if (H.selected || typeof exp.findSelectedExperienceId !== 'function' ||
        exp.findSelectedExperienceId.__aniketosTheme || !removedIds())
      return;
    var original = exp.findSelectedExperienceId;
    var swapped = function (o) {
      try {
        var ids = removedIds();
        if (o && typeof o === 'object') {
          var p = copy(o), drop = function (l) {
            return Array.isArray(l) ? l.filter(function (e) { return !gone(e, ids); }) : l;
          };
          p.experiences = drop(o.experiences);
          p.prevExperiences = drop(o.prevExperiences);
          if (p.fallbackId && ids[p.fallbackId]) p.fallbackId = undefined;
          var args = Array.prototype.slice.call(arguments);
          args[0] = p;
          return original.apply(this, args);
        }
      } catch (e) { T.fail('selected tile', e); }
      return original.apply(this, arguments);
    };
    swapped.__aniketosTheme = true;
    if (T.replace(exp, 'findSelectedExperienceId', swapped)) {
      H.selected = true;
      T.done('selected tile');
    }
  }
  /* rowMaxGames: the Games row keeps that many games; the system tiles
     (Game Library at the end) and our web tiles all stay. On the titles
     store's answer, one row per space id. */
  function rowLimit(items) {
    var max = Math.floor(num('rowMaxGames'));
    if (!(max >= 1 && max < 12) || !Array.isArray(items)) return items;
    var kept = 0;
    var out = items.filter(function (r) {
      if (!r || typeof r.titleId !== 'string' || r.titleId.indexOf('NPXS') === 0 ||
          hostTile(r.titleId))
        return true;
      return ++kept <= max;
    });
    if (out.length !== items.length) T.done('games in the row');
    return out.length === items.length ? items : out;
  }
  function hookTitles(exp) {
    var store = exp.default;
    if (H.titles || !store || typeof store.fetchTitleByUserId !== 'function' ||
        !Array.isArray(exp.spaceIds))
      return;
    var max = Math.floor(num('rowMaxGames'));
    if (!(max >= 1 && max < 12)) return;
    H.titles = true;
    var fetch = store.fetchTitleByUserId;
    store.fetchTitleByUserId = function () {
      return Promise.resolve(fetch.apply(this, arguments)).then(function (rows) {
        try {
          var at = exp.spaceIds.indexOf('game'), row = Array.isArray(rows) && rows[at];
          if (row && Array.isArray(row.items)) row.items = rowLimit(row.items);
        } catch (e) { T.fail('games in the row', e); }
        return rows;
      });
    };
    T.done('titles store');
  }

  /* ---- styles: Zhi's styles(), the parts of this round ---- */
  /* for what takes focus (icons, tabs): left/top move the place the focus
     sees, a transform does not */
  function shiftFocusable(style, x, y) {
    if (!style || (!x && !y)) return;
    var axis = function (a, b, d) {
      if (!d) return true;
      if (style.position !== 'absolute') {
        style[a] = (typeof style[a] === 'number' ? style[a] : 0) + d;
        return true;
      }
      if (typeof style[a] === 'number') { style[a] += d; return true; }
      if (typeof style[b] === 'number') { style[b] -= d; return true; }
      return false;
    };
    var okX = axis('left', 'right', x), okY = axis('top', 'bottom', y);
    if (!okX || !okY) T.shift(style, okX ? 0 : x, okY ? 0 : y);
  }
  function tileGap() {
    var g = num('rowTileGap');
    return g >= -100 && g <= 400 ? g : 8;
  }
  function tabsAlignPart() {
    var a = str('tabsAlign');
    return a === 'center' ? 0.5 : a === 'right' ? 1 : a === 'left' ? 0 : -1;
  }
  /* the strand's scroll style (translateX of the whole row) */
  function strandScroll(s) {
    var scroll = s.scroll;
    if (!scroll || !Array.isArray(scroll.transform)) {
      scroll = null;
      Object.keys(s).forEach(function (k) {
        var v = s[k];
        if (!scroll && !/^(position|selected)\d+$/.test(k) && v &&
            Array.isArray(v.transform) && v.transform[0] && v.transform[0].translateX &&
            typeof v.transform[0].translateX.interpolate === 'function')
          scroll = v;
      });
    }
    var sx = scroll && Array.isArray(scroll.transform) && scroll.transform[0]
                 ? scroll.transform[0].translateX : null;
    return sx && typeof sx.interpolate === 'function' ? { style: scroll, x: sx } : null;
  }
  /* ---- edge fade: each tile's opacity from its place on screen ---- */
  function edgeFadeOpacity(left, width) {
    var c = left + width / 2, inset = num('tileEdgeFadeInset');
    var min = Math.min(1, Math.max(0, num('tileEdgeFadeMin')));
    var L = num('tileEdgeFadeLeft'), R = num('tileEdgeFadeRight'), t = 1;
    if (L > 0) t = Math.min(t, (c - inset) / L);
    if (R > 0) t = Math.min(t, (1920 - inset - c) / R);
    t = Math.min(1, Math.max(0, t));
    return min + (1 - min) * t * t * (3 - 2 * t);
  }
  /* screen [left, width] of the tile d places from the focused one */
  function edgeFadeBox(d) {
    var base = 172 + num('rowX'), gap = tileGap(), W = num('tileSize'), P = W + gap;
    if (d === 0) return [base + num('focusX'), num('focusSize')];
    if (d > 0) return [base + num('focusSize') + gap + 9 + num('rowGapAfter') + (d - 1) * P, W];
    return [base - 2 * gap - num('rowGapBefore') - W + (d + 1) * P, W];
  }
  function edgeFade(s) {
    var sc = strandScroll(s), A = T.rn && T.rn.Animated, n = 0;
    if (!sc) { T.log('edge fade: no scroll style'); return; }
    var M = 0;
    while (s['position' + M]) M++;
    var P = num('tileSize') + tileGap();
    if (M < 2 || !(P > 0)) return;
    var ks = [];
    for (var k = -M; k <= M; k++) ks.push(k);
    var out = ks.map(function (k) {
      if (!on('tileEdgeFadeFocused') && k === 0) return 1;
      var b = edgeFadeBox(k);
      return Math.round(edgeFadeOpacity(b[0], b[1]) * 1000) / 1000;
    });
    var inR = ks.map(function (k) { return k * P; });
    var canAdd = A && typeof A.add === 'function';
    for (var N = 0; N < M; N++) {
      var st = s['position' + N];
      if (!st || typeof st !== 'object') continue;
      var px = Array.isArray(st.transform) && st.transform[0] ? st.transform[0].translateX : null;
      if (canAdd && px != null) {
        st.opacity = A.add(px, sc.x).interpolate({ inputRange: inR, outputRange: out,
                                                     extrapolate: 'clamp' });
      } else {
        /* no Animated.add: pool slot N taken as the index */
        var input = [];
        for (var j = M - 1; j >= 0; j--) input.push(-j * P);
        st.opacity = sc.x.interpolate({ inputRange: input, extrapolate: 'clamp',
          outputRange: input.map(function (x) {
            return out[ks.indexOf(Math.max(-M, Math.min(M, N - Math.round(-x / P))))];
          }) });
      }
      n++;
    }
    if (n) T.done('edge fade');
  }
  /* the focused tile moved (focusX/Y): a translate before the scale of
     selectedN, growing with that scale */
  function focusShift(s) {
    var S = num('focusSize') / num('tileSize');
    if (!(Math.abs(S - 1) > 0.01)) return;
    for (var k in s) {
      if (!/^selected\d+$/.test(k) || !s[k] || typeof s[k] !== 'object') continue;
      var tr = Array.isArray(s[k].transform) ? s[k].transform.slice() : [];
      var sc = null;
      tr.forEach(function (t) { if (t && t.scale != null) sc = t.scale; });
      if (!sc || typeof sc.interpolate !== 'function') continue;
      var seg = function (v) {
        return sc.interpolate({ inputRange: S > 1 ? [1, S] : [S, 1],
                                outputRange: S > 1 ? [0, v] : [v, 0], extrapolate: 'clamp' });
      };
      tr.unshift({ translateY: seg(num('focusY')) }, { translateX: seg(num('focusX')) });
      s[k].transform = tr;
    }
    T.done('focused tile');
  }
  /* the hub view's small tile without the focus shift */
  function minimizedUnshift(s) {
    var Sm = num('focusSize') / num('tileSize'), mm = H.minScale, n = 0;
    if (!(mm > 0 && mm < 1) || !(Sm > 0)) return;
    for (var k in s) {
      if (!/^minimizeExperience\d+$/.test(k) || !s[k] || !Array.isArray(s[k].transform)) continue;
      var tr = s[k].transform.slice(), at = -1;
      tr.forEach(function (t, i) {
        if (t && t.scale != null && typeof t.scale.interpolate === 'function') at = i;
      });
      if (at < 0) continue;
      var scm = tr[at].scale;
      var undo = function (v) {
        return scm.interpolate({ inputRange: [mm, 1], outputRange: [-v / Sm, 0], extrapolate: 'clamp' });
      };
      tr.splice(at, 0, { translateX: undo(num('focusX')) }, { translateY: undo(num('focusY')) });
      s[k].transform = tr;
      n++;
    }
    if (n) T.done('small tile of the hub view');
  }
  /* extra space before / after the focused tile: the last translateX of
     selectedN (the row's offsets) gets the gaps at its ends */
  function focusGaps(s) {
    var Se = num('focusSize') / num('tileSize'), margin = tileGap();
    var h = num('tileSize') / Se / 2, before = -h, atFocus = margin / 2;
    var after = h + margin * Se, n = 0;
    if (!(after > atFocus)) return;
    for (var k in s) {
      if (!/^selected\d+$/.test(k) || !s[k] || !Array.isArray(s[k].transform)) continue;
      var tr = s[k].transform.slice(), last = -1;
      tr.forEach(function (t, i) { if (t && t.translateX != null) last = i; });
      var off = last >= 0 ? tr[last].translateX : null;
      if (!off || typeof off.interpolate !== 'function') continue;
      tr[last] = { translateX: off.interpolate({
        inputRange: [before, atFocus, after],
        outputRange: [before - num('rowGapBefore'), atFocus, after + num('rowGapAfter')],
        extrapolate: 'extend' }) };
      s[k].transform = tr;
      n++;
    }
    if (n) T.done('space around the focus');
  }
  function styles(s) {
    var px;
    /* the tile image (5.50 only: JSC draws no corner without its own clip;
       a Hermes Home takes BORDER_RADIUS, as in ZhiThemes) */
    if (s.imageWrapper && s.image && s.imageWrapper !== s.image &&
        typeof s.image.width === 'number' && changed('tileCorners') &&
        typeof HermesInternal === 'undefined') {
      s.image.borderRadius = num('tileCorners');
      s.image.overflow = 'hidden';
      s.imageWrapper.borderRadius = num('tileCorners');
      T.done('tile corners (image)');
    }
    /* the name next to the focused tile: its transform is rebuilt from the
       stock one each time (Home makes a sheet from the same object again at
       every tab change) */
    if (s.experienceTitleContainer && s.itemContainer &&
        (changed('tileNameX') || changed('tileNameY') || changed('tileNameScale') ||
         changed('tileNameColor'))) {
      var c = s.experienceTitleContainer;
      if (H.titleBase) {
        if (!H.titleBase.has(c))
          H.titleBase.set(c, Array.isArray(c.transform) ? c.transform.slice() : null);
        var cb = H.titleBase.get(c);
        if (cb) c.transform = cb.slice(); else delete c.transform;
      }
      T.shift(c, num('tileNameX'), num('tileNameY'));
      var scale = num('tileNameScale');
      if (scale > 0 && scale !== 1) {
        c.transform = (c.transform || []).concat([{ scale: scale }]);
        if (!c.transformOrigin) c.transformOrigin = 'left';
      }
      if (T.color(str('tileNameColor')) && s.tagText) s.tagText.color = str('tileNameColor');
      T.done('tile name');
    }
    /* Games / Media tabs */
    if (s.spaceSwitcher && s.spaceSwitcherItem && s.spaceSwitcherItemText) {
      var text = s.spaceSwitcherItemText;
      if (T.color(str('tabsColor'))) text.color = str('tabsColor');
      if (str('tabsFontStyle')) {
        var fs = T.fontStyle(str('tabsFontStyle'));
        for (var key in fs) text[key] = fs[key];
      }
      if (changed('tabsSpacing')) s.spaceSwitcherItem.marginRight = num('tabsSpacing');
      if (s.spaceSwitcherItemBlur) {
        if (changed('tabsInactiveOpacity'))
          s.spaceSwitcherItemBlur.opacity = num('tabsInactiveOpacity');
        /* the selected tab is bold, the others normal: the names change
           width and the tabs on the right moved at each change */
        if (on('tabsSameWeight'))
          s.spaceSwitcherItemBlur.fontWeight = text.fontWeight || 'bold';
      }
      if (!H.tabFontStock && typeof text.fontSize === 'number') H.tabFontStock = Math.round(text.fontSize);
      if ((px = T.fontSize(num('tabsFontSize')))) text.fontSize = px;
      if (H.tabText.indexOf(text) < 0) H.tabText.push(text);
      T.done('tabs');
    }
    /* the text under the selected top icon: only its colour (display none
       on its natively animated container took ShellUI down in ZhiThemes) */
    if (s.iconTextContainer && s.iconImage && s.iconText && on('hideIconLabels')) {
      s.iconText.color = 'transparent';
      T.done('icon labels hidden');
    }
    /* the clock's slot */
    if (s.clockWrapper && s.clock) {
      var own = on('ownClock');
      if (typeof s.clockWrapper.marginLeft === 'number')
        s.clockWrapper.marginLeft += num('clockGap');
      /* the own clock place is set per element (clockElement) */
      if (!own) T.shift(s.clockWrapper, num('clockX'), num('clockY'));
      if (on('hideClock') && !own) s.clockWrapper.display = 'none';
      if (T.color(str('clockColor'))) s.clock.color = str('clockColor');
      var cs = T.fontStyle(str(own && str('ownClockFontStyle') ? 'ownClockFontStyle'
                                                               : 'clockFontStyle'));
      for (var ck in cs) s.clock[ck] = cs[ck];
      if ((px = T.fontSize(num('clockFontSize')))) s.clock.fontSize = px;
      if (typeof s.clock.fontSize === 'number') H.clockFont = Math.round(s.clock.fontSize);
      if (own && T.align(str('ownClockAlign'))) s.clock.textAlign = T.align(str('ownClockAlign'));
      if (H.clockWrap.indexOf(s.clockWrapper) < 0) H.clockWrap.push(s.clockWrapper);
      T.done('clock');
    }
    /* the top bar: tabs on the left, icons and clock on the right; its
       container is the Home's root view (the runtime's front layer) */
    if (s.spaceSwitcherWrapper && s.systemWrapper && s.container &&
        T.roots.indexOf(s.container) < 0)
      T.roots.push(s.container);
    if (s.experienceSwitcherWrapper && H.rowWrap.indexOf(s.experienceSwitcherWrapper) < 0)
      H.rowWrap.push(s.experienceSwitcherWrapper);
    keepWraps(s);
    if (s.spaceSwitcherWrapper && s.systemWrapper) {
      var tabs = s.spaceSwitcherWrapper, sys = s.systemWrapper;
      if (tabsAlignPart() >= 0) {
        /* a box tabsWidth wide from 84 + tabsX, the tabs aligned inside it */
        tabs.position = 'absolute';
        tabs.top = 0;
        tabs.left = 84 + num('tabsX');
        tabs.width = num('tabsWidth') > 0 ? num('tabsWidth') : 1752;
        tabs.marginLeft = 0;
        tabs.alignItems = { 0: 'flex-start', 0.5: 'center', 1: 'flex-end' }[tabsAlignPart()];
      } else if (typeof tabs.marginLeft === 'number') tabs.marginLeft += num('tabsX');
      shiftFocusable(tabs, 0, num('tabsY'));
      if (on('hideTabs')) tabs.display = 'none';
      if (typeof sys.marginRight === 'number') sys.marginRight -= num('iconsX');
      shiftFocusable(sys, 0, num('iconsY'));
      T.done('top bar');
    }
    /* the row's own sheet: the focus frame's corner, heights, rowX */
    if (s.experienceTitle && s.focusContainer && s.strandContainer) {
      var rowChanged = changed('tileSize') || changed('focusSize') || changed('tileCorners');
      if (rowChanged) {
        if (s.container) s.container.height = num('focusSize');
        s.focusContainer.borderRadius = num('tileCorners') * num('focusSize') / num('tileSize');
        if (s.optionsMenuStyle) {
          s.optionsMenuStyle.height = num('tileSize');
          s.optionsMenuStyle.width = num('tileSize');
        }
        s.strandContainer.height = num('focusSize');
      }
      if (num('rowX') && s.strandStyle && typeof s.strandStyle.marginLeft === 'number')
        s.strandStyle.marginLeft += num('rowX');
      if (rowChanged || num('rowX')) T.done('row styles');
    }
    /* the carousel (Hermes Home; 5.50 has no selectedN styles) */
    if (s.selected0 && s.position0) {
      H.slots = slotStyles(s);
      if (num('focusX') || num('focusY')) focusShift(s);
      if (num('rowGapAfter') || num('rowGapBefore')) focusGaps(s);
      if (on('tileEdgeFade')) edgeFade(s);
    }
    if (s.minimizeExperience0 && on('fixDetails') && (num('focusX') || num('focusY')))
      minimizedUnshift(s);
    if (s.experienceSwitcherWrapper && s.spaceSwitcherWrapper && changed('rowOffsetY')) {
      s.experienceSwitcherWrapper.marginTop = num('rowOffsetY');
      T.done('row position');
    }
  }
  /* StyleSheet.create gave back other objects: those are the ones drawn */
  function created(s, r) {
    if (!r || typeof r !== 'object' || r === s) return;
    if (s.spaceSwitcherItemText && r.spaceSwitcherItemText &&
        H.tabText.indexOf(r.spaceSwitcherItemText) < 0)
      H.tabText.push(r.spaceSwitcherItemText);
    if (s.clockWrapper && r.clockWrapper && H.clockWrap.indexOf(r.clockWrapper) < 0)
      H.clockWrap.push(r.clockWrapper);
    if (s.spaceSwitcherWrapper && s.systemWrapper && r.container &&
        T.roots.indexOf(r.container) < 0)
      T.roots.push(r.container);
    if (s.experienceSwitcherWrapper && r.experienceSwitcherWrapper &&
        H.rowWrap.indexOf(r.experienceSwitcherWrapper) < 0)
      H.rowWrap.push(r.experienceSwitcherWrapper);
    if ((s.spaceSwitcherWrapper && s.systemWrapper) ||
        (s.experienceTitle && s.focusContainer && s.strandContainer))
      keepWraps(r);
    if (s.selected0 && s.position0 && r.selected0) H.slots = slotStyles(r);
  }
  /* round 5: the carousel's slot views (selectedN: the slot's place, the
     focus scale and the gaps), in slot order */
  function slotStyles(s) {
    var out = [];
    for (var n = 0; s['selected' + n] && n < 64; n++) out.push(s['selected' + n]);
    return out;
  }
  function slotOf(style) {
    for (var n = 0; n < H.slots.length; n++)
      if (style === H.slots[n] || T.hasStyle(style, H.slots[n])) return n;
    return -1;
  }
  /* round 4: the bar's right group and the row's strand, measured for the
     editor (the strand stands in when the row wrapper gives no box) */
  function keepWraps(s) {
    if (s.spaceSwitcherWrapper && s.systemWrapper && H.sysWrap.indexOf(s.systemWrapper) < 0)
      H.sysWrap.push(s.systemWrapper);
    if (s.experienceTitle && s.focusContainer && s.strandContainer &&
        H.strandWrap.indexOf(s.strandContainer) < 0)
      H.strandWrap.push(s.strandContainer);
    if (s.experienceTitle && s.focusContainer && s.strandContainer &&
        H.focusWrap.indexOf(s.focusContainer) < 0)
      H.focusWrap.push(s.focusContainer);   /* round 5 */
  }

  /* ---- the own clock's place: our dressed stock clock moved so that it
     stands in the box ownClockX..+ownClockWidth (aligned), top ownClockY.
     Where the slot is on screen comes from the clock wrapper itself: its
     onLayout (place inside its parent, unaffected by transforms) and one
     window measurement of the host view, taken without our move. Without a
     measurement the slot stays and clockX/clockY apply. ---- */
  var CL = { inst: null, layout: null, base: null, applied: { x: 0, y: 0 },
             measuring: false, noMeasure: false, timer: null, last: '' };
  function redrawClock() {
    var A = globalThis.__aniketos;
    try { if (A && typeof A.redrawClock === 'function') A.redrawClock(); }
    catch (e) {}
  }
  function clockMeasured(x, y) {
    CL.measuring = false;
    if (typeof x !== 'number' || typeof y !== 'number' || !CL.layout) return;
    CL.base = { x: x - CL.applied.x, y: y - CL.applied.y,
                lx: CL.layout.x, ly: CL.layout.y };
    T.done('own clock measured');
    redrawClock();
  }
  function measureClock() {
    var inst = CL.inst;
    if (CL.measuring || !inst) return;
    try {
      if (typeof inst.measureInWindow === 'function') {
        CL.measuring = true;
        inst.measureInWindow(function (x, y) { clockMeasured(x, y); });
      } else if (typeof inst.measure === 'function') {
        CL.measuring = true;
        inst.measure(function (x, y, w, h, px, py) { clockMeasured(px, py); });
      } else if (!CL.noMeasure) {
        CL.noMeasure = true;
        T.log('own clock: no measure on the clock view; slot kept');
        redrawClock();
      }
    } catch (e) {
      CL.measuring = false;
      CL.noMeasure = true;
      T.fail('own clock measure', e);
    }
  }
  function clockLayout(ev) {
    var L = ev && ev.nativeEvent && ev.nativeEvent.layout;
    if (!L || typeof L.x !== 'number') return;
    var first = !CL.layout;
    CL.layout = { x: L.x, y: L.y, width: L.width, height: L.height };
    /* Home's start animation is over after a moment: measured then, once
       more later, and after each layout change */
    if (first) {
      setTimeout(measureClock, 1500);
      setTimeout(measureClock, 6000);
      setTimeout(function () {
        if (!CL.base && !CL.noMeasure) {
          CL.noMeasure = true;
          T.log('own clock: no measurement; slot kept');
          redrawClock();
        }
      }, 9000);
    } else if (CL.base) {
      clearTimeout(CL.timer);
      CL.timer = setTimeout(measureClock, 500);
    }
    var key = L.x + ',' + L.y + ',' + L.width;
    if (key !== CL.last) { CL.last = key; if (CL.base) redrawClock(); }
  }
  function clockMove() {
    if (CL.base && CL.layout) {
      var left = CL.base.x + (CL.layout.x - CL.base.lx);
      var top = CL.base.y + (CL.layout.y - CL.base.ly);
      var w = CL.layout.width, W = num('ownClockWidth') > 0 ? num('ownClockWidth') : w;
      var a = str('ownClockAlign'), target = num('ownClockX');
      if (a === 'center') target += (W - w) / 2;
      else if (a !== 'left') target += W - w;
      return { x: Math.round(target - left), y: Math.round(num('ownClockY') - top) };
    }
    if (CL.noMeasure) return { x: num('clockX'), y: num('clockY') };
    return null;
  }
  function clockRef(prev) {
    return function (inst) {
      CL.inst = inst || CL.inst;
      if (typeof prev === 'function') prev(inst);
      else if (prev && typeof prev === 'object') prev.current = inst;
    };
  }
  function isClockWrap(style) {
    for (var i = 0; i < H.clockWrap.length; i++)
      if (T.hasStyle(style, H.clockWrap[i])) return true;
    return false;
  }
  function clockElement(props) {
    var p = copy(props), before = props.onLayout;
    p.onLayout = function () {
      if (typeof before === 'function') before.apply(this, arguments);
      try { clockLayout(arguments[0]); } catch (e) { T.fail('own clock layout', e); }
    };
    if (!CL.refFn || CL.refOf !== props.ref) {
      CL.refOf = props.ref;
      CL.refFn = clockRef(props.ref);
    }
    p.ref = CL.refFn;
    var m = clockMove();
    if (m && (m.x || m.y)) {
      p.style = keep(props.style).concat([{ transform: [{ translateX: m.x },
                                                        { translateY: m.y }] }]);
      CL.applied = m;
      T.done('own clock place');
    } else CL.applied = { x: 0, y: 0 };
    return p;
  }

  /* ---- elements ---- */
  var ICONS = { 'system-search': 'search', 'system-settings': 'settings',
                'system-profile': 'profile' };
  function cap(s) { return s.charAt(0).toUpperCase() + s.slice(1); }
  function isHost(type) {
    return typeof type === 'string' || (T.rn && type === T.rn.View);
  }
  /* a top icon is IconAndText's View {style: iconContainer, testID}: moved
     by left/top (the focus sees it there) and scaled, or not drawn */
  function iconElement(pre, props) {
    if (on('hide' + cap(pre))) { T.done('icon hidden ' + pre); return T.HIDE; }
    /* drawn out of the bar by the bar module, at its own place */
    if (T.bar && typeof T.bar.outOfBar === 'function' && T.bar.outOfBar(pre)) return undefined;
    var x = num(pre + 'X'), y = num(pre + 'Y'), sc = num(pre + 'Scale');
    if (!x && !y && (sc === 1 || !(sc > 0))) return undefined;
    var st = {};
    if (x) st.left = x;
    if (y) st.top = y;
    if (sc > 0 && sc !== 1) st.transform = [{ scale: sc }];
    var p = copy(props);
    p.style = keep(props.style).concat([st]);
    T.done('icon moved ' + pre);
    return p;
  }
  function isTabText(style) {
    if (!Array.isArray(style)) return false;
    for (var i = 0; i < H.tabText.length; i++)
      if (style[0] === H.tabText[i]) return true;
    return false;
  }
  /* the pill: the selected tab's own View gets a background and a line;
     every tab the same padding, taken back by its margins, so the names
     stay where they were */
  function tabElement(props) {
    var text = props.children;
    if (!text || Array.isArray(text) || !text.props || !Array.isArray(text.props.style))
      return undefined;
    var selected = !text.props.style[1];
    var padX = Math.max(0, num('tabsPillPadX')), padY = Math.max(0, num('tabsPillPadY'));
    var bw = Math.max(0, num('tabsPillBorderWidth'));
    var st = { paddingLeft: padX, paddingRight: padX, paddingTop: padY,
               paddingBottom: padY, marginLeft: -padX,
               marginRight: Math.max(0, num('tabsSpacing') - padX),
               borderRadius: num('tabsPillCorners') };
    if (bw > 0) {
      st.borderWidth = bw;
      st.borderColor = selected ? T.color(str('tabsPillBorderColor')) || '#ffffff'
                                : 'transparent';
    }
    if (selected)
      st.backgroundColor = T.rgba(str('tabsPillColor') || '#ffffff', num('tabsPillOpacity')) ||
                           'rgba(255, 255, 255, 0.18)';
    var p = copy(props);
    p.style = keep(props.style).concat([st]);
    T.done('tabs pill');
    return p;
  }
  /* the name next to the focused tile: a Text without style or testID */
  function isTileName(props) {
    return props.ellipsizeMode === 'marquee' && props.numberOfLines === 1 &&
           props.style == null && props.testID == null &&
           typeof props.children === 'string';
  }
  /* the elements whose boxes the editor wants (contract r2 6.2) */
  function measureId(type, props) {
    var id = props.testID;
    if (typeof id === 'string' && ICONS[id] && isHost(type)) return ICONS[id];
    if (id === 'aniketos-hen' && isHost(type)) return 'henIcon';
    if (props.name === 'space-switcher') return 'tabs';
    if (props.style != null) {
      if (H.clockWrap.length && isClockWrap(props.style)) return on('ownClock') ? 'ownClock' : 'clock';
      if (anyStyle(props.style, H.rowWrap)) return 'tiles';
      if (anyStyle(props.style, H.sysWrap)) return 'system';
      if (anyStyle(props.style, H.strandWrap)) return 'strand';
      var A = T.rn && T.rn.Animated, n = H.slots.length && A && type === A.View ? slotOf(props.style) : -1;
      if (n >= 0) return 'slot' + n;
    }
    if (T.rn && type === T.rn.Text && isTileName(props)) return 'tileName';
    return '';
  }
  function anyStyle(style, list) {
    for (var i = 0; i < list.length; i++) if (T.hasStyle(style, list[i])) return true;
    return false;
  }
  /* round 4: always on in a themed Home (the editor's boxes and row); the
     look hooks only when a field needs them */
  function element(type, props) {
    var r = needElements ? elementLook(type, props) : undefined;
    if (r === T.HIDE) return r;
    if ('selectedItem' in props && Array.isArray(props.data) && typeof props.renderItem === 'function')
      noteStrand(props);
    else if (props.loadComponents && props.selected && typeof props.spaceId === 'string')
      RW.rowSpace = props.spaceId;   /* the row element around the strand */
    else if (typeof props.name === 'string' && props.name.indexOf('space-switcher-') === 0)
      noteGlyph(props);
    var id = measureId(type, props);
    return id ? T.measure(id, r || props) : r;
  }
  function elementLook(type, props) {
    var rn = T.rn, p = null, st;
    if (!rn) return undefined;
    var id = props.testID;
    if (typeof id === 'string') {
      if (ICONS[id] && isHost(type)) return iconElement(ICONS[id], props);
      if (id.indexOf('platformIcon-') === 0 && on('hidePS5Icon')) {
        T.done('PS5 icon hidden');
        return T.HIDE;
      }
    }
    var name = props.name;
    if (typeof name === 'string') {
      if (name === 'space-switcher' && tabsAlignPart() >= 0) {
        p = copy(props);
        p.style = keep(props.style).concat([{ alignSelf: tabsAlignPart() === 0.5 ? 'center'
                                              : tabsAlignPart() === 1 ? 'flex-end' : 'flex-start' }]);
        T.done('tabs aligned');
        return p;
      }
      if (name.indexOf('space-switcher-') === 0 && props.focusable === true && on('tabsPillOn'))
        return tabElement(props);
    }
    /* the row's strand: the space between its tiles */
    if (props.itemMargin === 8 && 'selectedItem' in props && tileGap() !== 8 &&
        typeof props.keyExtractor === 'function') {
      p = copy(props);
      p.itemMargin = tileGap();
      T.done('space between tiles');
      return p;
    }
    /* the hub/library page keeps the stock margin with a changed row */
    if (H.hubMargin !== null && 'HubCache' in props && props.hubStyles &&
        typeof props.marginTop === 'number' && props.marginTop !== H.hubMargin) {
      p = copy(props);
      p.marginTop = H.hubMargin;
      T.done('hub margin');
      return p;
    }
    if (on('ownClock') && H.clockWrap.length && props.style && isClockWrap(props.style))
      return clockElement(props);
    if (type !== rn.Text) return undefined;
    /* Texts */
    if (isTabText(props.style)) {
      st = {};
      if (str('tabsFontStyle')) st = T.fontStyle(str('tabsFontStyle'));
      if (on('tabsPillOn') && !props.style[1] && T.color(str('tabsPillTextColor')))
        st.color = str('tabsPillTextColor');
      if (str('fontStyle')) st = merge(T.fontStyle(str('fontStyle')), st);
      for (var k in st) {
        p = copy(props);
        p.style = props.style.concat([st]);
        return p;
      }
      return undefined;
    }
    if (isTileName(props)) {
      st = str('fontStyle') ? T.fontStyle(str('fontStyle')) : {};
      if (T.color(str('tileNameColor'))) st.color = str('tileNameColor');
      if (str('tileNameFontStyle')) st = merge(st, T.fontStyle(str('tileNameFontStyle')));
      /* hidden: transparent (Zhi brings it back in the hub view with an
         Animated.Text; ours stays hidden there) */
      if (on('hideTileName')) st.opacity = 0;
      for (var n in st) {
        p = copy(props);
        p.style = st;
        T.done('tile name text');
        return p;
      }
      return undefined;
    }
    if (str('fontStyle')) {
      p = copy(props);
      p.style = keep(props.style).concat([T.fontStyle(str('fontStyle'))]);
      T.done('font style');
      return p;
    }
    return undefined;
  }
  function merge(target, extra) {
    for (var k in extra) target[k] = extra[k];
    return target;
  }

  /* ---- round 4: the row as Home draws it, for the editor's Console look:
     the strand's own data (each experience's id, name, iconPath,
     bgImagePath) and its selected item, one ANIKETOS:theme|tile line per
     tile when a row changed and one |focus line when the focus settled ---- */
  var RW = { data: {}, sel: {}, sent: {}, space: '', rowSpace: '', timer: null, last: 0,
             focusSent: '', assets: null, stock: null, bgCache: null, cached: false,
             glyphs: {}, homeSent: '' };
  function plainPath(p) {
    var s = p && typeof p === 'object' ? p.uri : p;
    if (typeof s !== 'string') return '';
    s = s.replace(/^file:\/\//, '').split('?')[0];
    return s.charAt(0) === '/' && s.length <= 240 ? s : '';
  }
  function strandSpace(data) {
    var i, id;
    for (i = 0; i < data.length; i++)
      if (data[i] && typeof data[i].spaceId === 'string' && data[i].spaceId) return data[i].spaceId;
    for (i = 0; i < data.length; i++) {
      id = data[i] && data[i].id;
      if (id === 'NPXS40071') return 'game';
      if (id === 'NPXS40139') return 'media';
    }
    return '';
  }
  function tileKind(id, space) {
    if (id === STORE) return 'store';
    if (T.folders && T.folders.isFolderId(id)) return 'folder';
    if (hostTile(id)) return 'web';
    if (id.indexOf('NPXS') === 0) return 'system';
    return space === 'game' ? 'game' : 'app';
  }
  function tileOf(e, space) {
    var id = e && typeof e.id === 'string' ? e.id.slice(0, 40) : '';
    if (!id) return null;
    var name = e.experienceName || e.titleName || e.name;
    return { id: id, name: typeof name === 'string' ? name.slice(0, 80) : '',
             kind: tileKind(id, space), icon: plainPath(e.iconPath) || plainPath(e.icon0PathWithTs),
             bg: cacheBg(id) || plainPath(e.bgImagePath) || plainPath(e.pic0PathWithTs) };
  }
  /* round 5: the art Home shows behind a focused tile is
     cachedBgImages(user).findById(id).bgImagePath, else the tile's own
     bgImagePath; the cache is filled by Home's useBgImagesQuery (a system
     tile's own bg_<id>.dds, a game's art). The cache is one of the bundle's
     Cached lists, kept when Home looks a tile up in it ({id, bgImagePath}). */
  function hookCached(exp) {
    var C = exp.Cached, P = typeof C === 'function' ? C.prototype : null;
    if (RW.cached || !P || typeof P.findBy !== 'function' || typeof P.pluck !== 'function' ||
        P.findBy.__aniketosTheme)
      return;
    var findBy = P.findBy;
    var f = function (key, value) {
      var r = findBy.apply(this, arguments);
      try {
        if (key === 'id' && r && typeof r === 'object' && RW.bgCache !== this &&
            'bgImagePath' in r && 'id' in r && Object.keys(r).length === 2) {
          RW.bgCache = this;
          T.done('background cache');
          rowSoon();
        }
      } catch (e) {}
      return r;
    };
    f.__aniketosTheme = true;
    if (T.replace(P, 'findBy', f)) RW.cached = true;
  }
  function cacheBg(id) {
    var c = RW.bgCache, r = null;
    if (!c || typeof c.findById !== 'function') return '';
    try { r = c.findById(id); } catch (e) { return ''; }
    var b = r && r.bgImagePath;
    return b ? plainPath(b) || plainPath(b.blurUri) : '';
  }
  /* round 5: the console glyph in front of a tab's name (a private-use
     character of the system font), per space id, as hex */
  function noteGlyph(props) {
    var t = props.children, c = t && t.props ? t.props.children : null;
    var first = typeof c === 'string' ? c : Array.isArray(c) && typeof c[0] === 'string' ? c[0] : '';
    var code = first.charCodeAt(0), space = props.name.slice(15, 79);
    if (code >= 0xe000 && code <= 0xf8ff) RW.glyphs[space] = code.toString(16);
    else delete RW.glyphs[space];
  }
  /* once the row settled (0.8 s) and at most once a second, coalesced */
  function rowSoon() {
    clearTimeout(RW.timer);
    RW.timer = setTimeout(function () {
      RW.last = Date.now();
      try { sendRow(); } catch (e) { T.fail('row report', e); }
    }, Math.max(800, RW.last + 1000 - Date.now()));
  }
  function noteStrand(props) {
    var data = props.data, space = data.length ? strandSpace(data) || RW.rowSpace : '';
    if (!space) return;
    var sel = typeof props.selectedItem === 'string' ? props.selectedItem : '';
    if (RW.data[space] === data && RW.sel[space] === sel && RW.space === space) return;
    RW.data[space] = data;
    RW.sel[space] = sel;
    RW.space = space;
    rowSoon();
  }
  function focusOf(space) {
    var sel = RW.sel[space] || '', data = RW.data[space] || [];
    for (var i = 0; i < data.length; i++) if (data[i] && data[i].id === sel) return sel;
    /* a game inside a folder stays selected after a reload: its folder is */
    var fo = sel && T.folders && T.folders.ofGame ? T.folders.ofGame(sel) : null;
    return fo ? fo.id : sel;
  }
  /* the firmware's default background, by name from Home's own asset table */
  function stockBg() {
    if (RW.stock === null && RW.assets) {
      try { RW.stock = plainPath(RW.assets.getImageUrl('bg_hub_default.dds')); }
      catch (e) { RW.stock = ''; }
    }
    return RW.stock || '';
  }
  function sendRow() {
    for (var space in RW.data) {
      var data = RW.data[space], items = [];
      for (var i = 0; i < data.length && items.length < 64; i++) {
        var t = tileOf(data[i], space);
        if (t) items.push(t);
      }
      var key = JSON.stringify(items);
      if (RW.sent[space] === key) continue;
      RW.sent[space] = key;
      items.forEach(function (t, n) {
        T.sayJson('tile', { s: space, i: n, n: items.length, t: t });
      });
    }
    sendHome(true);
    var focus = focusOf(RW.space), folders = T.folders;
    var f = { s: RW.space, focus: focus, open: folders && folders.open ? folders.open() : '',
              stock: stockBg() };
    var fk = JSON.stringify(f);
    if (fk === RW.focusSent) return;
    RW.focusSent = fk;
    T.sayJson('focus', f);
    /* the boxes again once the row stopped moving: the focused tile and its
       neighbours (round 5), the folder title while a folder is focused */
    setTimeout(function () { try { T.report(); } catch (e) { T.fail('report', e); } }, 600);
  }
  /* round 5: the slot boxes as the focused tile and its neighbours on
     screen (left to right; the focus is the slot nearest the row's focus
     container, else the widest); always all four ids, 0,0,0,0 = none */
  function slotBoxes(got) {
    var list = [], k, i, f = -1;
    for (k in got) {
      if (!/^slot\d+$/.test(k)) continue;
      var b = got[k];
      delete got[k];
      if (b[2] > 0 && b[3] > 0 && b[0] + b[2] > 0 && b[0] < 1920) list.push(b);
    }
    if (!list.length) return;
    list.sort(function (a, b) { return a[0] - b[0]; });
    /* the focus is the one slot drawn wider than all others (its scale);
       focusContainer is every tile's own wrapper, so it cannot tell. When
       no slot is wider (11.40 measures without the transforms) no tile box
       is sent: the editor keeps its own rules */
    var best = 0, ties = 0, none = [0, 0, 0, 0];
    for (i = 0; i < list.length; i++) {
      if (list[i][2] > best) { best = list[i][2]; f = i; ties = 0; }
      else if (list[i][2] === best) ties++;
    }
    if (ties || list.length < 2) f = -1;
    if (f < 0) {
      got.tileFocus = got.tilePrev = got.tileNext = got.tileNext2 = none;
      return;
    }
    got.tileFocus = list[f];
    got.tilePrev = list[f - 1] || none;
    got.tileNext = list[f + 1] || none;
    got.tileNext2 = list[f + 2] || none;
  }
  T.boxHooks.push(slotBoxes);
  /* which custom tabs Home's own script went in with (none when it is out),
     so the editor's bar shows the tabs Home really draws; sent at 2 s and
     6 s, the second after the start's first box line (which drops the
     report of the Home start before) */
  function sendHome(changedOnly) {
    var A = globalThis.__aniketos, C = globalThis.__aniketosConfig;
    var inn = !!(A && !A.off && A.patched && A.patched.spaceIds), tabs = [];
    if (inn && C && Array.isArray(C.tabs))
      C.tabs.forEach(function (t) { if (t && typeof t.id === 'string') tabs.push(t.id.slice(0, 64)); });
    /* the tab names' text size as Home draws them (the editor draws the tabs at it) */
    var font = 0;
    for (var i = 0; i < H.tabText.length && !font; i++)
      if (H.tabText[i] && typeof H.tabText[i].fontSize === 'number') font = Math.round(H.tabText[i].fontSize);
    /* round 5: which look drew it, Home's stock sizes, every text size the
       console takes, the HEN clock's sizes, the tab glyphs, the battery and
       the values the row used */
    var sizes = [], table = T.rn && T.rn.FontSizePS, ck = C && C.clock, pad = null;
    if (table && typeof table === 'object')
      for (var name in table)
        if (typeof table[name] === 'number' && table[name] > 0 && name.indexOf('5X') < 0 &&
            sizes.indexOf(table[name]) < 0)
          sizes.push(table[name]);
    sizes.sort(function (a, b) { return a - b; });
    try { pad = T.bar && typeof T.bar.pad === 'function' ? T.bar.pad() : null; } catch (e) {}
    var o = { script: !!A, tabs: tabs, font: font, theme: T.measureOnly ? '' : T.name,
              themed: !T.measureOnly, font_stock: H.tabFontStock || font, font_sizes: sizes,
              time_font: ck && ck.on && ck.ts > 0 ? T.fontSize(ck.ts) : H.clockFont,
              date_font: ck && ck.on && ck.date ? T.fontSize(ck.ds) : 0,
              glyphs: RW.glyphs, pad: pad && typeof pad === 'object'
                ? { pct: typeof pad.pct === 'number' ? pad.pct : null, charging: !!pad.charging } : null,
              row: { tileSize: num('tileSize'), focusSize: num('focusSize'), rowTileGap: tileGap(),
                     rowGapAfter: num('rowGapAfter'), rowGapBefore: num('rowGapBefore'),
                     focusX: num('focusX'), focusY: num('focusY'), rowX: num('rowX'),
                     rowOffsetY: num('rowOffsetY'), rowMaxGames: num('rowMaxGames'),
                     stock_tile: H.stockTile, stock_focus: H.stockFocus } };
    var key = JSON.stringify(o);
    if (changedOnly && key === RW.homeSent) return;
    RW.homeSent = key;
    T.sayJson('home', o);
  }
  T.listen('folder', rowSoon);

  function onModule(exp) {
    if (!exp || typeof exp !== 'object') return;
    if (exp === T.rn) { hookAnimations(exp); return; }
    if (!RW.assets && exp.SystemAssets && typeof exp.SystemAssets.getImageUrl === 'function')
      RW.assets = exp.SystemAssets;
    hookCached(exp);
    rowConstants(exp);
    topConstants(exp);
    springs(exp);
    hookAtom(exp);
    hookSelected(exp);
    hookTitles(exp);
  }
  function ready() {
    var keys = [];
    for (var k in PS5) if (changed(k)) keys.push(k);
    T.log((keys.length ? 'theme fields in use: ' + keys.join(',')
                                  : 'every field at the PS5 look'));
    if (num('textShadow') > 0)
      T.log('textShadow needs added texts; not drawn in this version');
    [2000, 6000].forEach(function (ms) {
      setTimeout(function () { try { sendHome(); } catch (e) { T.fail('home report', e); } }, ms);
    });
  }
  /* the look part of the element hook only when a field needs it (round 4:
     the hook itself is always on for the editor's boxes and row) */
  var ELEMENT_FIELDS = ['searchX', 'searchY', 'searchScale', 'settingsX', 'settingsY',
    'settingsScale', 'profileX', 'profileY', 'profileScale', 'hideSearch', 'hideSettings',
    'hideProfile', 'hidePS5Icon', 'tabsAlign', 'tabsPillOn', 'rowTileGap', 'tileSize',
    'focusSize', 'tileCorners', 'rowOffsetY', 'hubOffset', 'rowX', 'ownClock',
    'tabsFontStyle', 'fontStyle', 'tileNameColor', 'tileNameFontStyle', 'hideTileName'];
  var needElements = false;
  for (var f = 0; f < ELEMENT_FIELDS.length; f++)
    if (changed(ELEMENT_FIELDS[f])) needElements = true;
  T.register({ name: 'home', apps: ['home'], module: onModule, styles: styles,
               created: created, element: element, ready: ready });
})();)JS"
