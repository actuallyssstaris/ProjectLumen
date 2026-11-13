/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* The Home theme's folders module (contract r2, 8.2), ported from Zhi's
 * theme.js game folders (folderRecord, folderRecords, hookAppItems,
 * folderRowProps, folderStrand, folderItem, folderTileKeys, FolderTileName,
 * FolderGame, FolderLink, FolderStrip, FolderTitle, folderHubHidden,
 * hookOptionsMenu for folders).
 *
 * PS4 style: a folder is a tile in the row. The app list's answer loses the
 * folder's games and gets one record per folder (a copy of its first game's
 * record with the fake titleId AKFLDnnnn, which never matches a real title),
 * at the folder's position. While a folder tile is selected (or after X,
 * foldersOpenWithX) its games show in a strip under (or over) the row;
 * the native focus stays on the folder tile, whose own keys then move
 * through the strip (left / right), start the game (X, through the
 * bundle's own useLink, as the tiles do) or close it (O, up, down).
 *
 * Changed for AniketosHEN:
 * - folders come from the personal layout (T.layout.folders, layout.json),
 *   not from the theme's folders field; the theme gives the look fields;
 * - folder icons are pictures in /data/AniketosHEN/covers/folders (made by
 *   the Connect editor); no mosaic or folder background is made on the
 *   console;
 * - the folder edits are rows of ours in the native Options menu
 *   (game_options_menu.cpp, theme_layout.cpp): this script tells ShellUI
 *   which folder or game a menu is for (ANIKETOS:theme|folder|...) and
 *   gives a folder tile its two rows (Rename, Delete), whose press goes to
 *   ShellUI like every row of ours;
 * - our custom and smart tabs never show folders; our web tiles stay out.
 *
 * Plain ES5, ASCII only. */
R"JS((function () {
  var T = globalThis.__aniketosThemeRT;
  if (!T || T.app !== 'home' || typeof T.register !== 'function') return;
  /* round 5: no theme (Home measured for the editor only): nothing of this module */
  if (T.measureOnly) return;
  var V = T.V, L = T.layout || {};
  var DIR = typeof L.dir === 'string' ? L.dir : '/user/data/AniketosHEN/covers/';
  var STR = L.strings && typeof L.strings === 'object' ? L.strings : {};
  var FLD = 'AKFLD';
  var GAME = /^[A-Z]{4}\d{5}$/;
  /* sel: the selected folder tile ('' none, null not known yet after a start) */
  var F = { sel: null, open: '', idx: 0, entries: {}, of: {}, hubs: {}, links: {},
            openers: [], rowOnFocus: null, told: {}, rows: { game: null, media: null },
            rowSent: 0, recordLogs: 0, menuFolder: '' };

  function num(k, d) { var n = Number(V[k]); return isFinite(n) ? n : d; }
  function flag(k, d) { return typeof V[k] === 'boolean' ? V[k] : d; }
  function str(k) { return typeof V[k] === 'string' ? V[k] : ''; }
  function copy(o) { var p = {}; for (var k in o) p[k] = o[k]; return p; }
  function fid(n) { return FLD + ('000' + (n + 1)).slice(-4); }
  function isFolderId(id) { return typeof id === 'string' && id.indexOf(FLD) === 0 && id.length === 9; }

  /* the folders of the layout, with their games */
  var LIST = null;
  function folderList() {
    if (LIST) return LIST;
    LIST = [];
    var raw = Array.isArray(L.folders) ? L.folders : [];
    var seen = {};
    for (var n = 0; n < raw.length && n < 64; n++) {
      var f = raw[n];
      if (!f || typeof f.name !== 'string' || !f.name || !Array.isArray(f.titles)) continue;
      var ids = f.titles.filter(function (t) {
        if (typeof t !== 'string' || !GAME.test(t) || seen[t]) return false;
        seen[t] = true;
        return true;
      });
      if (!ids.length) continue;
      var pos = typeof f.pos === 'number' && f.pos >= 0 ? f.pos : Math.round(num('foldersPosition', 1));
      var alpha = typeof f.alpha === 'number' && f.alpha >= 0 ? Math.min(1, f.alpha)
                                                              : Math.max(0, Math.min(1, num('foldersAlpha', 1)));
      LIST.push({ n: n, id: fid(n), name: f.name, space: f.space === 'media' ? 'media' : 'game',
                  pos: Math.max(0, Math.min(100, pos)), icon: typeof f.icon === 'string' ? f.icon : '',
                  color: T.color(f.color) || '', alpha: alpha, ids: ids });
    }
    return LIST;
  }
  function folderOfGame(id) {
    var fs = folderList();
    for (var i = 0; i < fs.length; i++) if (fs[i].ids.indexOf(id) >= 0) return fs[i];
    return null;
  }
  function folderById(id) {
    var fs = folderList();
    for (var i = 0; i < fs.length; i++) if (fs[i].id === id) return fs[i];
    return null;
  }
  function folderByName(name) {
    if (typeof name !== 'string') return null;
    var fs = folderList();
    for (var i = 0; i < fs.length; i++) if (fs[i].name === name) return fs[i];
    return null;
  }
  function has(list, name) {
    return Array.isArray(list) && list.indexOf(name) >= 0;
  }
  /* the folder's own picture, else the default one, else '' (first game's) */
  function folderIcon(f) {
    if (f.icon && has(L.folderIcons, f.icon)) return DIR + 'folders/' + f.icon;
    if (L.defaultIcon && has(L.folderIcons, L.defaultIcon)) return DIR + 'folders/' + L.defaultIcon;
    return '';
  }
  function plainPath(p) { return String(p || '').split('?')[0]; }
  function changed() { T.changed('folder'); }

  /* ---- folders in the app list (Zhi's folderRecord / folderRecords) ---- */
  function folderRecord(f, first, base, gid) {
    var src = first || base, rec = copy(src);
    var icon = folderIcon(f) || (first ? first.icon0PathWithTs : '/user/appmeta/' + gid + '/icon0.png');
    rec.titleId = f.id;
    rec.titleName = f.name;
    if (!first) rec.conceptId = '0';   /* never the conceptId of another game */
    rec.deeplinkUri = null;
    rec.hubAppUri = first && first.hubAppUri ? first.hubAppUri
                  : (f.space === 'media' ? 'psmediahub:main?titleId=' : 'pshome:gamehub?titleId=') + gid;
    F.hubs[rec.hubAppUri] = true;
    rec.icon0PathWithTs = icon;
    rec.localConceptId = 'cid:local:' + f.id;
    rec.sndPathWithTs = null;
    var noArt = !first || !rec.pic0PathWithTs;
    if (noArt) rec.pic0PathWithTs = '/user/appmeta/' + gid + '/pic0.png';
    var ci = copy(src.conceptInfo || {});
    ci.iconPathWithTs = icon;
    if (noArt) ci.bgImagePathWithTs = rec.pic0PathWithTs;
    rec.conceptInfo = ci;
    return rec;
  }
  function recordOf(id, items) {
    for (var i = 0; i < items.length; i++) if (items[i] && items[i].titleId === id) return items[i];
    return null;
  }
  function game(id, items, space) {
    var r = recordOf(id, items);
    var all = T.allRecords && T.allRecords[space];
    if (!r && Array.isArray(all)) r = recordOf(id, all);
    if (r) {
      if (typeof r.deeplinkUri === 'string' && r.deeplinkUri) F.links[id] = r.deeplinkUri;
      return { id: id, name: r.titleName || id, icon: plainPath(r.icon0PathWithTs), rec: r };
    }
    var g = T.allGames && T.allGames[id];
    if (g) {
      if (g.link) F.links[id] = g.link;
      return { id: id, name: g.name || id, icon: g.icon || '', rec: null };
    }
    return null;
  }
  function folderRecords(items, space) {
    var fs = folderList();
    var base = null, i;
    for (i = 0; i < items.length; i++) {
      var r = items[i];
      if (!r || typeof r.titleId !== 'string') continue;
      if (isFolderId(r.titleId)) return items;
      if (!base && T.isGame(r)) base = r;
    }
    if (!base) base = items.filter(function (x) { return x && typeof x.titleId === 'string'; })[0];
    if (!base) return items;
    var inside = {}, mine = [];
    fs.forEach(function (f) {
      if (f.space !== space) return;
      var games = f.ids.map(function (id) { return game(id, items, space); })
                       .filter(function (g) { return g; });
      if (!games.length) return;
      mine.push({ f: f, games: games });
      f.ids.forEach(function (id) { inside[id] = true; });
      F.entries[f.id] = { name: f.name, color: f.color, alpha: f.alpha, games: games };
      games.forEach(function (g) { F.of[g.id] = f.id; });
    });
    if (!mine.length) return items;
    var res = items.filter(function (x) { return !x || !inside[x.titleId] || !T.isGame(x); });
    /* the places the folder games left go to the next titles (the Home
       keeps its number of items, Zhi's rule), before the system tiles */
    var gone = items.length - res.length - mine.length, all = T.allRecords && T.allRecords[space];
    if (gone > 0 && Array.isArray(all)) {
      var have = {};
      res.forEach(function (x) { if (x) have[x.titleId] = true; });
      var end = res.length;
      while (end > 0 && res[end - 1] && /^NPXS/.test(String(res[end - 1].titleId))) end--;
      var extra = [];
      all.forEach(function (x) {
        if (extra.length >= gone || !T.isGame(x) || have[x.titleId] || inside[x.titleId]) return;
        extra.push(x);
      });
      res = res.slice(0, end).concat(extra, res.slice(end));
    }
    mine.map(function (m) {
      var first = m.games[0].rec;
      return { pos: m.f.pos, n: m.f.n, rec: folderRecord(m.f, first, base, m.games[0].id) };
    }).sort(function (a, b) { return a.pos - b.pos || a.n - b.n; })
      .forEach(function (t) {
        var at = Math.max(0, Math.min(res.length, t.pos));
        res = res.slice(0, at).concat([t.rec], res.slice(at));
      });
    if (F.recordLogs++ < 4)
      T.log('folders in the ' + space + ' row: ' + res.slice(0, 16).map(function (x) {
        return x && x.titleId;
      }).join(','));
    T.done('folders');
    setTimeout(changed, 0);
    return res;
  }
  /* the row the Home shows, for the editor (ANIKETOS:theme|row|...) */
  function noteRow(items, space) {
    F.rows[space] = items.map(function (x) {
      if (!x || typeof x.titleId !== 'string') return '';
      if (isFolderId(x.titleId)) {
        var f = folderById(x.titleId);
        return f ? 'F:' + f.name.replace(/[;,=|]/g, ' ') : '';
      }
      return x.titleId;
    }).filter(function (x) { return x; });
    var both = F.rows.game && F.rows.media;
    if (F.rowSent >= 2 || (F.rowSent === 1 && !both)) return;
    if (F.rowSent === 0 && !both && space !== 'game') return;
    F.rowSent++;
    T.say('row', 'game=' + (F.rows.game || []).join(',') + ';media=' + (F.rows.media || []).join(','));
  }
  function hidesFolderGames(items) {
    for (var i = 0; i < items.length; i++)
      if (items[i] && folderOfGame(items[i].titleId)) return true;
    return false;
  }
  var ITEMS = { hooked: false };
  function hookItems(exp) {
    var acc = exp && exp.AppBrowseItemAccessor;
    if (ITEMS.hooked || !acc || typeof acc.getItems !== 'function') return;
    ITEMS.hooked = true;
    var getItems = acc.getItems;
    var patch = function (res) {
      try {
        if (!res || typeof res !== 'object' || !Array.isArray(res.items)) return res;
        var space = T.itemsSpace(res.items);
        if (!space) return res;
        var items = folderList().length ? folderRecords(res.items, space) : res.items;
        noteRow(items, space);
        if (items === res.items) return res;
        var c = copy(res);
        c.items = items;
        return c;
      } catch (e) { T.fail('folders in the app list', e); }
      return res;
    };
    var wrapped = function (ctx) {
      var r = getItems.apply(this, arguments);
      if (T.isTabCtx && T.isTabCtx(ctx)) return r;
      if (!r || typeof r.then !== 'function') return patch(r);
      return r.then(function (res) {
        if (T.allRecords || !folderList().length || !res || !Array.isArray(res.items) ||
            !hidesFolderGames(res.items) || typeof T.whenAll !== 'function')
          return patch(res);
        /* the games that went into folders leave room for others: the
           first time every title is asked for now (Zhi's allWaiters) */
        return new Promise(function (ok) { T.whenAll(function () { ok(patch(res)); }, 2500); });
      });
    };
    wrapped.__aniketosTheme = true;
    if (T.replace(acc, 'getItems', wrapped)) T.done('app list (folders)');
  }

  /* ---- the row: what is selected, the strand, the tabs' way down ---- */
  var focusWraps = typeof WeakMap === 'function' ? new WeakMap() : null;
  function rowProps(props) {
    var f = props.onFocus;
    if (typeof f !== 'function' || !focusWraps) return undefined;
    if (props.spaceId === 'game' || props.spaceId === 'media' || props.spaceId == null) F.rowOnFocus = f;
    var w = focusWraps.get(f);
    if (!w) {
      w = function (a) {
        try {
          var id = a && a.item && a.item.id;
          if (typeof id === 'string') {
            var sel = isFolderId(id) ? id : '';
            if (sel !== F.sel) {
              F.sel = sel;
              if (F.open && F.open !== sel) setOpen('');
              changed();
            }
          }
        } catch (e) { T.fail('folder focus', e); }
        return f.apply(this, arguments);
      };
      focusWraps.set(f, w);
    }
    if (props.onFocus === w) return undefined;
    var p = copy(props);
    p.onFocus = w;
    return p;
  }
  /* the strand keeps a game of a folder as selectedItem after a reload:
     the folder is selected instead, and the Home is told once */
  function strandProps(props) {
    var fo = folderOfGame(props.selectedItem);
    if (!fo || !Array.isArray(props.data)) return undefined;
    var at = -1;
    for (var i = 0; i < props.data.length; i++) if (props.data[i] && props.data[i].id === fo.id) at = i;
    if (at < 0) return undefined;
    var g = props.selectedItem, tell = F.rowOnFocus, data = props.data;
    if (tell && F.told[g] !== data && (F.told[g + '#'] || 0) < 8) {
      F.told[g] = data;
      F.told[g + '#'] = (F.told[g + '#'] || 0) + 1;
      setTimeout(function () {
        try { tell({ item: data[at], index: at }); } catch (e) { T.fail('folder tell', e); }
      }, 0);
    }
    var p = copy(props);
    p.selectedItem = fo.id;
    T.done('folder strand');
    return p;
  }
  /* the tabs' (and the bar's) way down to a game of a folder: the folder */
  function layerProps(props) {
    var f = props.focusCustomSettings;
    if (!f || typeof f !== 'object' || typeof f.downCandidate !== 'string') return undefined;
    if (f.rightCandidate !== 'home-system' && props.name !== 'home-system') return undefined;
    var fo = folderOfGame(f.downCandidate);
    if (!fo) return undefined;
    var g = copy(f);
    g.downCandidate = fo.id;
    var p = copy(props);
    p.focusCustomSettings = g;
    return p;
  }

  /* ---- open / close and the keys of an open folder ---- */
  function stripShown() {
    return !!F.sel && !!F.entries[F.sel] && (!flag('foldersOpenWithX', true) || F.open === F.sel);
  }
  function isOpen() { return !!F.open && F.open === F.sel && !!F.entries[F.sel]; }
  function setOpen(id) {
    F.open = id || '';
    F.idx = 0;
    var f = id && F.entries[id];
    T.say('folder', f ? 'open=' + f.name.replace(/[^ -~]/g, '?') : 'close');
    if (id && T.refreshAll) T.refreshAll(200, 'folder open');
    changed();
  }
  function move(d) {
    var f = F.entries[F.sel];
    if (!f) return;
    var i = Math.max(0, Math.min(f.games.length - 1, F.idx + d));
    if (i === F.idx) return;
    F.idx = i;
    changed();
  }
  function launch() {
    var f = F.entries[F.sel], g = f && f.games[F.idx], open = F.openers[F.idx];
    if (!g) return;
    T.log('folder: start a game' + (typeof open === 'function' ? '' : ' (no useLink)')); /* no title id in the log */
    try { if (typeof open === 'function') open(); } catch (e) { T.fail('folder start', e); }
  }
  function pressed(e) { return !e || !e.keyEventType || e.keyEventType === 'Down'; }
  /* X on a folder tile: onItemPress(...) is called while the tile renders
     and gives back the X handler */
  function itemProps(props) {
    var e = props.experience;
    if (!e || typeof e !== 'object' || !isFolderId(e.id) || typeof props.onItemPress !== 'function')
      return undefined;
    var p = copy(props), id = e.id;
    p.onItemPress = function () {
      return function () {
        F.sel = id;
        if (isOpen() && F.open === id) launch();
        else setOpen(id);
      };
    };
    T.done('folder tile');
    return p;
  }
  var keyFns = {};
  var KEYS = ['onLeftKeyDown', 'onRightKeyDown', 'onUpKeyDown', 'onDownKeyDown', 'onBackKeyDown'];
  function tileKeys(props) {
    var id = props.name;
    var k = keyFns[id];
    if (!k) {
      k = keyFns[id] = { orig: {} };
      var guard = function (name, act) {
        return function (e) {
          if (F.sel !== id || !isOpen())
            return typeof k.orig[name] === 'function' ? k.orig[name].apply(this, arguments) : true;
          if (name === 'onUpKeyDown' || name === 'onDownKeyDown') {
            if (pressed(e)) setOpen('');
            return typeof k.orig[name] === 'function' ? k.orig[name].apply(this, arguments) : true;
          }
          if (pressed(e) || (e && e.keyEventType === 'Repeat' &&
                             (name === 'onLeftKeyDown' || name === 'onRightKeyDown')))
            act();
          return false;
        };
      };
      k.onLeftKeyDown = guard('onLeftKeyDown', function () { move(-1); });
      k.onRightKeyDown = guard('onRightKeyDown', function () { move(1); });
      k.onUpKeyDown = guard('onUpKeyDown', function () { setOpen(''); });
      k.onDownKeyDown = guard('onDownKeyDown', function () { setOpen(''); });
      k.onBackKeyDown = guard('onBackKeyDown', function () { setOpen(''); });
    }
    var p = null;
    KEYS.forEach(function (n) {
      if (props[n] === k[n]) return;
      if (typeof props[n] === 'function') k.orig[n] = props[n];
      p = p || copy(props);
      p[n] = k[n];
    });
    if (p) T.done('folder tile keys');
    return p || undefined;
  }
  /* the hub page under a folder is its first game's: out of the screen
     while the folder is selected (not once the focus went into it) */
  function hubHidden(props) {
    return !!(F.hubs[props.hubUrl] && (F.sel || F.sel === null) && !props.isHubFocused);
  }

  /* ---- what is drawn (components of ours, T.component) ---- */
  function ring() { return T.color(str('foldersRingColor')) || '#ffffff'; }
  function stripSize() { var s = num('foldersStripSize', 120); return s > 0 ? s : 120; }
  function gameUri(g) {
    var cover = T.cover ? T.cover(g.id, '1x1') : '';
    var path = cover || g.icon;
    return path ? (path.charAt(0) === '/' ? 'file://' : '') + path : '';
  }
  function linkOf(id) { return F.links[id] || 'psgm:play?id=' + id; }
  /* useLink (a hook of the bundle) in T.component's pre step, which runs
     on every render, also once the component is switched off */
  function folderOpener(props) {
    return (F.openers[props.index] = T.useLink ? T.useLink(linkOf(props.game.id)) : null);
  }
  /* one game of the strip */
  var FolderGame = T.component('FolderGame', function (props) {
    var R = T.React, rn = T.rn, g = props.game, size = stripSize();
    var on = props.index === F.idx;
    var w = Math.max(0, num('foldersRingWidth', 4));
    var corners = Math.round(size * num('tileCorners', 16) / (num('tileSize', 106) || 106));
    var uri = gameUri(g);
    return R.createElement(rn.View, {
      style: { width: size + 2 * w, height: size + 2 * w, borderRadius: corners + w, padding: w,
               backgroundColor: on ? ring() : 'transparent', transform: [{ scale: on ? 1.06 : 1 }] } },
      R.createElement(rn.View, {
        style: { width: size, height: size, borderRadius: corners, overflow: 'hidden',
                 backgroundColor: 'rgba(255,255,255,0.08)', opacity: on ? 1 : 0.75 } },
        uri && rn.Image ? R.createElement(rn.Image, { source: { uri: uri }, resizeMode: 'cover',
                                                      style: { width: size, height: size } }) : null));
  }, ['folder'], folderOpener);
  /* a game out of the strip's window still needs its useLink */
  var FolderLink = T.component('FolderLink', function () { return null; }, [], folderOpener);
  /* Text sizes only from FontSizePS (anything else is fatal): the nearest
     size up to 72, scaled above it; no table = no size given */
  function bigText(px, color, box) {
    var base = T.fontSize(Math.min(px, 72)), st = { color: color };
    if (base) st.fontSize = base;
    if (base && px > base * 1.05) {
      var k = px / base, w = box.width || 1500;
      box.transform = [{ translateX: w / 2 * (k - 1) }, { translateY: base * 0.7 * (k - 1) }, { scale: k }];
    }
    return st;
  }
  var FolderStrip = T.component('FolderStrip', function () {
    var R = T.React, rn = T.rn;
    var f = stripShown() && F.entries[F.sel];
    if (!f) return null;
    var size = stripSize(), gap = Math.max(0, num('foldersStripGap', 16));
    var ringW = Math.max(0, num('foldersRingWidth', 4));
    var x = 172 + num('rowX', 0) + num('foldersStripX', 0);
    var top = 126 + num('rowOffsetY', 0) + num('focusY', 0);
    var focusH = num('focusSize', 168) || 168;
    var above = flag('foldersStripAbove', false);
    var y = (above ? top - size - 90 : top + focusH + 54) + num('foldersStripY', 0);
    var fit = Math.max(1, Math.floor((1920 - x - 40) / (size + gap)));
    var max = num('foldersStripMax', 0) > 0 ? Math.min(num('foldersStripMax', 0), fit) : fit;
    var first = Math.max(0, Math.min(f.games.length - max, F.idx - Math.floor(max / 2)));
    var shown = f.games.slice(first, first + max);
    var items = shown.map(function (g, j) {
      return R.createElement(rn.View, { key: 'ak-fg-' + g.id, style: { marginRight: gap - 2 * ringW } },
        R.createElement(FolderGame, { game: g, index: first + j }));
    });
    var hidden = f.games.map(function (g, i) {
      return i >= first && i < first + max ? null
           : R.createElement(FolderLink, { key: 'ak-fl-' + g.id, game: g, index: i });
    });
    var out = [];
    if (flag('foldersStripBgOn', true)) {
      var pad = Math.max(0, num('foldersStripBgPadding', 16));
      var w = shown.length * (size + gap) - gap;
      out.push(R.createElement(rn.View, { key: 'ak-fbg', style: {
        position: 'absolute', left: x - pad, top: y - pad, width: w + 2 * pad, height: size + 2 * pad,
        borderRadius: Math.max(0, num('foldersStripBgCorners', 24)),
        backgroundColor: T.color(str('foldersStripBg')) || f.color || T.color(str('foldersColor')) || '#24345a',
        opacity: Math.max(0, Math.min(1, num('foldersStripBgOpacity', 0.6))) } }));
    }
    out.push(R.createElement(rn.View, T.measure('folderStrip', { key: 'ak-fgames',
      style: { position: 'absolute', left: x, top: y, flexDirection: 'row' } }), items.concat(hidden)));
    var cur = f.games[F.idx] || f.games[0];
    if (!flag('foldersHideName', false) && cur) {
      var below = above ? top + focusH + 60 : y + size + 40;
      var box = { position: 'absolute', left: 172 + num('rowX', 0) + num('foldersNameX', 0),
                  top: below + num('foldersNameY', 0), width: 1500 };
      var st = bigText(num('foldersNameSize', 54) || 54, '#ffffff', box);
      out.push(R.createElement(rn.View, { key: 'ak-fname', pointerEvents: 'none', style: box },
        R.createElement(rn.Text, { numberOfLines: 2, style: st }, cur.name)));
    }
    T.done('folder strip');
    return R.createElement(rn.View, { pointerEvents: 'none',
      style: { position: 'absolute', left: 0, top: 0, width: 1920, height: 1080 } }, out);
  }, ['folder', 'titles']);
  var FolderTitle = T.component('FolderTitle', function () {
    var R = T.React, rn = T.rn;
    var f = F.sel && F.entries[F.sel];
    if (!f || !f.name || stripShown()) return null;
    var box = { position: 'absolute', left: num('folderTitleX', 172), top: num('folderTitleY', 560), width: 1600 };
    var st = bigText(num('folderTitleSize', 72) || 72, T.color(str('folderTitleColor')) || '#ffffff', box);
    T.done('folder title');
    return R.createElement(rn.View, T.measure('folderTitle', { pointerEvents: 'none', style: box }),
                           R.createElement(rn.Text, { numberOfLines: 1, style: st }, f.name));
  }, ['folder']);
  /* the folder tile's name: the highlighted game's while the folder is open */
  var FolderTileName = T.component('FolderTileName', function (props) {
    var p = copy(props.textProps), f = folderByName(p.children);
    var e = f && F.entries[f.id];
    if (e && F.sel === f.id && isOpen() && e.games[F.idx]) p.children = e.games[F.idx].name;
    return props.make(props.type, p);
  }, ['folder']);
  var HubGate = T.component('HubGate', function (props) {
    var el = props.el;
    if (!el || !el.props || !hubHidden(el.props) || !T.React.cloneElement) return el;
    T.done('folder hub hidden');
    return T.React.cloneElement(el, { style: [el.props.style, { top: 2000 }] });
  }, ['folder']);
  function isTileName(props) {
    return props.ellipsizeMode === 'marquee' && props.numberOfLines === 1 &&
           props.style == null && props.testID == null && typeof props.children === 'string';
  }

  /* ---- the Options menu of a folder tile and of a game in an open
     folder: ShellUI's rows (contract r2 D26) ---- */
  var MENU = { done: false };
  function menuItem(id, label, url) {
    return { id: id, label: label, disabled: false, actionId: undefined, actionUrl: url,
             subItems: undefined };
  }
  function stripGame() {
    var f = isOpen() && F.entries[F.sel];
    return f && f.games[F.idx] ? { game: f.games[F.idx], folder: f } : null;
  }
  function hookOptionsMenu(exp) {
    if (MENU.done || typeof exp.fetchExperienceOptionsByTitleId !== 'function' ||
        exp.fetchExperienceOptionsByTitleId.__aniketosTheme)
      return;
    MENU.done = true;
    var fetchFn = exp.fetchExperienceOptionsByTitleId;
    var fetchWrapped = function (titleId) {
      try {
        if (isFolderId(titleId)) {
          var f = folderById(titleId);
          if (!f) return Promise.resolve([]);
          /* ShellUI learns the folder first: its rows act on it */
          T.say('folder', 'menu=' + f.name.replace(/[^ -~]/g, '?') + ' n=' + f.n);
          T.done('folder menu');
          return Promise.resolve([
            menuItem('MENU_ID_ANIKETOS_FOLDER_RENAME', STR.folderRename || 'Rename folder',
                     'OnionHEN?ThemeFolderRename'),
            menuItem('MENU_ID_ANIKETOS_FOLDER_DELETE', STR.folderDelete || 'Delete folder',
                     'OnionHEN?ThemeFolderDelete')]);
        }
        if (typeof titleId === 'string' && GAME.test(titleId)) {
          var fo = folderOfGame(titleId), sg = stripGame();
          var space = fo ? fo.space : (T.allGames && T.allGames[titleId] && T.allGames[titleId].space) ||
                      (has(F.rows.media, titleId) ? 'media' : 'game');
          T.say('folder', 'game=' + titleId + ' space=' + space +
                ' in=' + (fo && sg && sg.game.id === titleId ? 'n' + fo.n : '-'));
        }
      } catch (e) { T.fail('folder menu', e); }
      return fetchFn.apply(this, arguments);
    };
    fetchWrapped.__aniketosTheme = true;
    if (T.replace(exp, 'fetchExperienceOptionsByTitleId', fetchWrapped)) T.done('options menu');
    var hookFn = exp.useExperienceOptionsMenu;
    if (typeof hookFn !== 'function' || hookFn.__aniketosTheme) return;
    /* in an open folder the menu is the highlighted game's */
    var hookWrapped = function (args) {
      var s = args && typeof args === 'object' && isFolderId(args.titleId) &&
              F.sel === args.titleId ? stripGame() : null;
      if (!s) return hookFn.apply(this, arguments);
      var a = copy(args);
      a.titleId = s.game.id;
      a.titleName = s.game.name;
      return hookFn.call(this, a);
    };
    hookWrapped.__aniketosTheme = true;
    T.replace(exp, 'useExperienceOptionsMenu', hookWrapped);
  }

  /* ---- hooks ---- */
  function element(type, props) {
    if (props.focusCustomSettings && typeof props.focusCustomSettings === 'object')
      return layerProps(props);
    if (props.loadComponents && 'selected' in props && props.spaceId != null)
      return rowProps(props);
    if ('selectedItem' in props && typeof props.renderItem === 'function' &&
        typeof props.keyExtractor === 'function')
      return strandProps(props);
    if (props.experience && typeof props.onItemPress === 'function')
      return itemProps(props);
    if (props.focusable === true && isFolderId(props.name))
      return tileKeys(props);
    return undefined;
  }
  function render(type, props, make) {
    if ('hubUrl' in props && 'focusLayerName' in props && F.hubs[props.hubUrl])
      return make(HubGate, { el: make(type, props) });
    if (T.rn && type === T.rn.Text && isTileName(props) && folderByName(props.children))
      return make(FolderTileName, { type: type, textProps: props, make: make,
                                    fallback: make(type, props) });
    return undefined;
  }
  function onModule(exp) {
    if (!exp || typeof exp !== 'object') return;
    hookItems(exp);
    /* also with no folder yet: the first one made from a Media app needs its space */
    if (V.folderMenu !== false) hookOptionsMenu(exp);
  }
  var on = folderList().length > 0;
  if (on) {
    T.front('ak-folder-title', function () {
      return flag('foldersTitle', true) ? T.React.createElement(FolderTitle, { key: 'ak-folder-title' }) : null;
    });
    T.front('ak-folder-strip', function () {
      return T.React.createElement(FolderStrip, { key: 'ak-folder-strip' });
    });
  }
  /* open(): the open folder's tile id ('' none), for the editor's row report */
  T.folders = { isFolderId: isFolderId, ofGame: folderOfGame,
                open: function () { return isOpen() ? F.open : ''; } };
  T.register({ name: 'folders', apps: ['home'], module: onModule,
               element: on ? element : undefined, render: on ? render : undefined,
               ready: function () { if (on) T.log('folders: ' + folderList().length); } });
})();)JS"
