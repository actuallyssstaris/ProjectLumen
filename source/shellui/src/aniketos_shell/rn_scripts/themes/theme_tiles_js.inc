/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* The Home theme's tiles module (contract r2, 8.2): pictures per game
 * (covers on the tiles, backgrounds behind them), the game order (ours),
 * and every installed title read once from the app database, which the
 * folders module and the order use. Ported from Zhi's theme.js
 * (customPics, customChoice, customPick, ownBgRecords, fetchAllTitles,
 * hookAppItems).
 *
 * Changed for AniketosHEN:
 * - the pictures are the personal library /data/AniketosHEN/covers (the
 *   file list and the choices come with the theme config as T.layout);
 * - the picture goes into the app list's record (icon0PathWithTs,
 *   pic0PathWithTs), so the Home loads it itself everywhere it shows the
 *   game; no Image source swap and no SceneControl hook;
 * - game order (ours): the titles of layout.order[space] first, in that
 *   order, then the rest as the Home orders them; system tiles, our web
 *   tiles and folders keep their places;
 * - the rows of our custom and smart tabs keep their own order
 *   (__aniketos.tabCtx); 2x3, 92x43 and logo pictures are kept but not
 *   shown this round; animated tiles are not part of this version.
 *
 * Plain ES5, ASCII only. */
R"JS((function () {
  var T = globalThis.__aniketosThemeRT;
  if (!T || T.app !== 'home' || typeof T.register !== 'function') return;
  /* round 5: no theme (Home measured for the editor only): nothing of this module */
  if (T.measureOnly) return;
  var V = T.V, L = T.layout || {};
  var DIR = typeof L.dir === 'string' ? L.dir : '/user/data/AniketosHEN/covers/';
  var GAME = /^[A-Z]{4}\d{5}$/;
  var X = { pics: null, items: false, logs: 0 };

  function hostTile(id) {
    var A = globalThis.__aniketos;
    try { return !!(A && typeof A.isHostTile === 'function' && A.isHostTile(id)); }
    catch (e) { return false; }
  }
  /* a row query of our custom or smart tabs (home_inject_js.inc keeps them) */
  T.isTabCtx = function (ctx) {
    var A = globalThis.__aniketos;
    return !!(A && A.tabCtx && A.tabCtx[ctx]);
  };
  /* a game of the row (not a system tile, web tile or folder) */
  T.isGame = function (r) {
    return !!r && typeof r.titleId === 'string' && GAME.test(r.titleId) &&
           r.titleId.indexOf('NPXS') !== 0 && !hostTile(r.titleId);
  };
  /* the space of a row's answer: the Game Library is the Games row's last
     tile, the Media Gallery the Media row's (Zhi's rule) */
  T.itemsSpace = function (items) {
    var game = false, media = false;
    for (var i = 0; i < items.length; i++) {
      var id = items[i] && items[i].titleId;
      if (id === 'NPXS40071') game = true;
      if (id === 'NPXS40139') media = true;
    }
    return game && !media ? 'game' : media && !game ? 'media' : '';
  };

  /* ---- pictures per game: <ID>_<fmt>_<n>.<png|jpg|jpeg> ---- */
  function pictures() {
    if (X.pics) return X.pics;
    X.pics = {};
    var files = Array.isArray(L.files) ? L.files : [];
    for (var i = 0; i < files.length; i++) {
      var m = /^([A-Z]{4}\d{5})_(1x1|2x3|92x43|16x9|logo)_(\d{1,3})\.(png|jpe?g)$/i.exec(String(files[i]));
      if (!m) continue;
      var k = m[1].toUpperCase() + '/' + m[2].toLowerCase();
      (X.pics[k] = X.pics[k] || []).push({ n: parseInt(m[3], 10), file: String(files[i]) });
    }
    for (var key in X.pics) X.pics[key].sort(function (a, b) { return a.n - b.n; });
    return X.pics;
  }
  /* the picture chosen for a game in a format: its path, or '' (0 = the
     game's own picture; not chosen = picture 1, else the first; Zhi's
     customChoice) */
  T.cover = function (id, fmt) {
    if (typeof id !== 'string' || !GAME.test(id)) return '';
    fmt = fmt || '1x1';
    if (fmt === '16x9' ? V.customBgOn !== true : V.customTilesOn !== true) return '';
    var list = pictures()[id + '/' + fmt];
    if (!list || !list.length) return '';
    var c;
    if (fmt === '16x9') c = L.backgrounds && L.backgrounds[id];
    else c = L.covers && L.covers[id] && L.covers[id][fmt];
    if (c === 0) return '';
    if (typeof c !== 'number') c = 1;
    var pick = list[0];
    for (var i = 0; i < list.length; i++) if (list[i].n === c) pick = list[i];
    return DIR + pick.file;
  };
  function withPictures(r) {
    if (!T.isGame(r)) return r;
    var icon = T.cover(r.titleId, '1x1'), bg = T.cover(r.titleId, '16x9');
    if (!icon && !bg) return r;
    var c = {}, ci = {}, k;
    for (k in r) c[k] = r[k];
    for (k in (r.conceptInfo || {})) ci[k] = r.conceptInfo[k];
    if (icon) { c.icon0PathWithTs = icon; ci.iconPathWithTs = icon; }
    if (bg) { c.pic0PathWithTs = bg; ci.bgImagePathWithTs = bg; }
    if (r.conceptInfo && typeof r.conceptInfo === 'object') c.conceptInfo = ci;
    if (X.logs++ < 6) T.log('pictures:' + (icon ? ' tile' : '') + (bg ? ' background' : '')); /* no title id: the log reaches klog */
    T.done(icon ? 'covers' : 'backgrounds');
    if (icon && bg) T.done('backgrounds');
    return c;
  }

  /* ---- game order (ours) ---- */
  function ordered(items, space) {
    var list = L.order && Array.isArray(L.order[space]) ? L.order[space] : null;
    if (!list || !list.length) return items;
    var rank = {}, i;
    for (i = 0; i < list.length; i++) if (!(list[i] in rank)) rank[list[i]] = i;
    var slots = [], games = [], have = {};
    for (i = 0; i < items.length; i++)
      if (T.isGame(items[i])) { slots.push(i); games.push(items[i]); have[items[i].titleId] = true; }
    if (!games.length) return items;
    /* a listed title the Home left out of its row comes from every title */
    var all = T.allRecords && T.allRecords[space], pool = games.slice();
    if (Array.isArray(all))
      for (i = 0; i < all.length; i++)
        if (T.isGame(all[i]) && all[i].titleId in rank && !have[all[i].titleId]) {
          have[all[i].titleId] = true;
          pool.push(all[i]);
        }
    var pinned = pool.filter(function (r) { return r.titleId in rank; })
                     .sort(function (a, b) { return rank[a.titleId] - rank[b.titleId]; });
    var rest = games.filter(function (r) { return !(r.titleId in rank); });
    var out = items.slice(), next = pinned.concat(rest);
    var same = true;
    for (i = 0; i < slots.length; i++) {
      if (out[slots[i]] !== next[i]) same = false;
      out[slots[i]] = next[i];
    }
    if (same) return items;
    T.done('game order');
    return out;
  }
  function patch(res, ctx) {
    if (!res || typeof res !== 'object' || !Array.isArray(res.items)) return res;
    var items = res.items, tab = T.isTabCtx(ctx);
    var space = tab ? '' : T.itemsSpace(items);
    var out = space ? ordered(items, space) : items;
    var changed = out !== items, pics = [];
    for (var i = 0; i < out.length; i++) {
      var r = withPictures(out[i]);
      if (r !== out[i]) changed = true;
      pics.push(r);
    }
    if (!changed) return res;
    var copy = {};
    for (var k in res) copy[k] = res[k];
    copy.items = pics;
    return copy;
  }

  /* ---- every installed title, from the app database (Zhi's
     fetchAllTitles): the same query the Home makes for its row, without
     the row's filter and with a big limit, once per space. The folders
     and the order use it for titles the row leaves out. ---- */
  var COLUMNS = ['bgMatteType', 'conceptId', 'conceptInfo', 'deeplinkUri', 'hubAppUri',
                 'icon0PathWithTs', 'localConceptId', 'pic0PathWithTs', 'pinnedStatus',
                 'sndPathWithTs', 'titleId', 'titleName'];
  var SORT = [{ fieldName: 'sortPriority', ordering: 'ascend' },
              { fieldName: 'altPinnedStatus', ordering: 'descend' },
              { fieldName: 'lastAccessDate', ordering: 'descend' }];
  var ALL = { asked: false, fails: 0, waiters: [], uid: null, acc: null, get: null,
              sort: null, columns: null, good: null, timer: null, at: 0 };
  T.allRecords = null;   /* {game: [records], media: [records]} */
  T.allGames = null;     /* id -> {id, name, icon, bg, space, link} */
  function wantAll() {
    var f = Array.isArray(L.folders) && L.folders.length;
    var o = L.order && ((L.order.game || []).length || (L.order.media || []).length);
    return !!(f || o);
  }
  /* cb() once every title is known, or after ms */
  T.whenAll = function (cb, ms) {
    if (T.allRecords || !wantAll()) { cb(); return; }
    var went = false, go = function () { if (!went) { went = true; cb(); } };
    ALL.waiters.push(go);
    setTimeout(go, ms);
    if (!ALL.asked && ALL.uid != null) fetchAll();
  };
  T.refreshAll = function (delay, why) {
    if (!ALL.acc || ALL.uid == null) return;
    clearTimeout(ALL.timer);
    ALL.timer = setTimeout(function () {
      ALL.timer = null;
      ALL.asked = false;
      if (why) T.log('all titles again (' + why + ')');
      fetchAll();
    }, delay);
  };
  function fetchAll() {
    if (ALL.asked || !ALL.acc || ALL.uid == null) return;
    ALL.asked = true;
    var acc = ALL.acc, getItems = ALL.get, uid = ALL.uid;
    var sorts = [ALL.good, SORT, ALL.sort, [{ fieldName: 'lastAccessDate', ordering: 'descend' }]]
      .filter(function (s, i, all) { return s && all.indexOf(s) === i; });
    var sortUsed = sorts[ALL.fails % sorts.length];
    var spaces = ['game', 'media'], got = {}, left = spaces.length, failed = false;
    var finish = function () {
      ALL.at = Date.now();
      if (failed) {
        ALL.fails++;
        T.log('all titles: failed (' + ALL.fails + ')');
        if (ALL.fails <= 6) T.refreshAll(3000, '');
      } else {
        ALL.good = sortUsed;
        ALL.fails = 0;
      }
      var all = {}, n = 0;
      spaces.forEach(function (sp) {
        (got[sp] || []).forEach(function (r) {
          if (!r || typeof r.titleId !== 'string' || all[r.titleId]) return;
          var ci = r.conceptInfo || {};
          all[r.titleId] = { id: r.titleId, name: r.titleName || r.titleId, space: sp,
            icon: String(r.icon0PathWithTs || ci.iconPathWithTs || '').split('?')[0],
            bg: String(r.pic0PathWithTs || ci.bgImagePathWithTs || '').split('?')[0],
            link: typeof r.deeplinkUri === 'string' ? r.deeplinkUri : '' };
          n++;
        });
      });
      if (n) {
        T.allGames = all;
        if (!failed) T.allRecords = { game: got.game || [], media: got.media || [] };
        T.log('all titles: ' + (got.game || []).length + ' games, ' + (got.media || []).length + ' media');
        T.done('all titles');
      }
      ALL.waiters.splice(0).forEach(function (f) { try { f(); } catch (e) {} });
      T.changed('titles');
    };
    spaces.forEach(function (sp) {
      try {
        var ad = acc.createAdapter();
        var ctx = ad && ad.ctxId;
        var cols = (ALL.columns || COLUMNS).slice();
        if (cols.indexOf('titleName') < 0) cols.push('titleName');
        var take = function (res) {
          if (!res || !Array.isArray(res.items)) failed = true;
          got[sp] = res && Array.isArray(res.items) ? res.items : [];
          try {
            if (typeof acc.deleteAdapter === 'function') {
              var d = acc.deleteAdapter(ctx);
              if (d && typeof d.then === 'function') d.then(null, function () {});
            }
          } catch (e) {}
          if (--left === 0) finish();
        };
        var query = function () {
          var r = getItems.call(acc, ctx, cols);
          if (r && typeof r.then === 'function')
            r.then(take, function (e) { T.log('all titles ' + sp + ': ' + e); take(null); });
          else take(r);
        };
        /* setSearchCondition is async: the query waits for it */
        var set = acc.setSearchCondition(ctx, { userId: uid, contentLimit: 1000,
                                                 filterTypeDispLocationSpace: sp }, sortUsed);
        if (set && typeof set.then === 'function')
          set.then(query, function (e) { T.log('all titles ' + sp + ' condition: ' + e); take(null); });
        else query();
      } catch (e) {
        T.log('all titles ' + sp + ': ' + e);
        failed = true;
        if (--left === 0) finish();
      }
    });
  }

  function hookAccessor(exp) {
    var acc = exp && exp.AppBrowseItemAccessor;
    if (X.items || !acc || typeof acc.getItems !== 'function' ||
        typeof acc.setSearchCondition !== 'function' || typeof acc.createAdapter !== 'function')
      return;
    X.items = true;
    var getItems = acc.getItems, cond = acc.setSearchCondition;
    ALL.acc = acc;
    ALL.get = getItems;
    var items = function (ctx, columns) {
      if (Array.isArray(columns) && columns.length) ALL.columns = columns;
      var r = getItems.apply(this, arguments);
      if (!r || typeof r.then !== 'function') {
        try { return patch(r, ctx); } catch (e) { T.fail('tiles', e); return r; }
      }
      return r.then(function (res) {
        try { return patch(res, ctx); } catch (e) { T.fail('tiles', e); return res; }
      });
    };
    items.__aniketosTheme = true;
    /* the condition only teaches us the user and the order the Home uses */
    var condition = function (ctx, c, sort) {
      var r = cond.apply(this, arguments);
      try {
        if (Array.isArray(sort) && sort.length && sort.every(function (o) {
              return o && typeof o === 'object' && typeof o.fieldName === 'string' && !('columnType' in o);
            }))
          ALL.sort = sort;
        if (c && typeof c === 'object' && c.userId != null && ALL.uid == null) {
          ALL.uid = c.userId;
          if (wantAll()) setTimeout(fetchAll, 1500);
        }
      } catch (e) { T.fail('tiles condition', e); }
      return r;
    };
    condition.__aniketosTheme = true;
    if (T.replace(acc, 'getItems', items) && T.replace(acc, 'setSearchCondition', condition))
      T.done('app list');
    else T.log('tiles: the app list is not replaceable');
  }

  var needed = V.customTilesOn === true || V.customBgOn === true || wantAll();
  T.register({ name: 'tiles', apps: ['home'],
               module: needed ? hookAccessor : undefined,
               ready: function () {
                 if (needed) T.log('tiles: ' + (Array.isArray(L.files) ? L.files.length : 0) +
                                   ' pictures, order ' + (L.order ? 'set' : 'none'));
               } });
})();)JS"
