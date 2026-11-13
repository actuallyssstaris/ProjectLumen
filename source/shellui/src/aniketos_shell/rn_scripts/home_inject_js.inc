/* JavaScript evaluated in Home's runtime right before its bundle (see
 * script_injector.cpp). `__aniketosConfig` is defined by the native side just
 * ahead of it: {app, tabs, tabsWatch, icon, glyph, presence, clock,
 * stockCaptions, tileRounding, webTiles, theme}; app is 'home' or
 * 'control-center', and tabs holds one {id, caption, label, limit, slot}
 * entry for every visible custom tab, after Games and Media (a theme never
 * adds tabs). theme is true when the theme scripts went into this Home start
 * (themes contract, 4.3-4.5). In the Control Center only
 * the presence dot, the clock and the size limit of action cards are touched.
 *
 * Home is a webpack bundle (modules come through the prelude's
 * __aniketosModules) whose screens are driven by data: the tab bar is
 * `spaceIds.map(...)`, a tab's caption is `textBySpaceId[id]`, and each
 * space's tile row is its own query to the app database, made with the space
 * id. Adding a space is therefore a matter of extending those tables, which
 * this script does as each module that owns one is initialised. Modules are
 * recognised by what they export, never by number or position, so a new
 * firmware's bundle is handled the same way as long as it keeps those names.
 *
 * Kept to plain ES5. */
R"JS((function () {
  var cfg = globalThis.__aniketosConfig;
  if (!cfg || globalThis.__aniketos) return;
  var A = globalThis.__aniketos = { patched: {}, errors: 0, tabCtx: {} };
  var HOME = cfg.app === 'home';
  function log(message) {
    try {
      console.log(message.charAt(0) === ':' ? 'ANIKETOS' + message
                                           : 'ANIKETOS ' + message);
    } catch (e) {}
  }
  /* x5Guard diagnostics (diag_prelude_js.inc): every shape looked for */
  var diag = (globalThis.__aniketosDiag || function () {
    var f = function () {};
    f.summary = f;
    return f;
  })(HOME ? 'HomeScript' : 'ControlCenterScript');
  /* listed once in the alive line, not a log line each */
  function once(name, id) {
    if (A.patched[name]) return false;
    A.patched[name] = id;
    diag(name, true, 'module ' + id);
    return true;
  }

  /* The user's custom tabs, after Games and Media, in their order. */
  var EXTRA = HOME && Array.isArray(cfg.tabs) ? cfg.tabs : [];
  function extraSpace(name) {
    for (var i = 0; i < EXTRA.length; i++)
      if (EXTRA[i].id === name) return EXTRA[i];
    return null;
  }

  /* The app database knows two spaces. Ours ask for the Games space with a
     content limit the native side recognises, and the native side swaps that
     one query's filter for their title ids. */
  function wrapAccessor(accessor, id) {
    var original = accessor.setSearchCondition;
    if (typeof original !== 'function' || original.__aniketos) return;
    var wrapped = function (ctxId, condition) {
      var extra = !A.off && condition &&
                  extraSpace(condition.filterTypeDispLocationSpace);
      /* Themes r2: the theme's folders, order and row report leave the rows
         of our tabs alone */
      if (extra) A.tabCtx[ctxId] = extra.id;
      else delete A.tabCtx[ctxId];
      if (extra) {
        var copy = {};
        for (var key in condition) copy[key] = condition[key];
        copy.filterTypeDispLocationSpace = 'game';
        copy.contentLimit = extra.limit;
        arguments[1] = copy;
      }
      return original.apply(this, arguments);
    };
    wrapped.__aniketos = true;
    try {
      accessor.setSearchCondition = wrapped;
      once('AppBrowseItemAccessor.setSearchCondition', id);
    } catch (e) { log('accessor not writable: ' + e); }
  }

  /* Games and Media under the captions the native text hook gives them (the
     user's name, the glyph in front): React lays the bar out for the text a
     tab shows, so the tabs are where they belong from the first frame
     instead of being moved after each of React's layouts. */
  function captionStockTabs(text, id) {
    var stock = cfg.stockCaptions;
    if (!HOME || !stock || !text || typeof text !== 'object') return;
    for (var key in stock) {
      var name = stock[key][0], glyph = stock[key][1];
      if (!name && !glyph) continue;
      /* Home keeps a getter there that gives a text element the system
         translates (RCTVirtualTextObject, msgid_games / msgid_media). The
         user's name replaces it; the glyph goes in front of it, the
         translation left to the system as before. */
      var d = Object.getOwnPropertyDescriptor(text, key);
      if (!d || d.__aniketos) continue;
      var original = d.get ? d.get : (function (v) {
        return function () { return v; };
      })(d.value);
      if (!d.configurable) {
        log('caption of ' + key + ' is fixed; left as it is');
        continue;
      }
      try {
        var getter = (function (get, name, glyph) {
          return function () {
            if (A.off) return get.call(this);
            if (name) return name;
            var v = get.call(this), R = A.React;
            if (typeof v === 'string' || typeof v === 'number')
              return glyph + ' ' + v;
            if (R && typeof R.isValidElement === 'function' &&
                R.isValidElement(v))
              return [glyph + ' ', v];
            /* 5.50: a native text object, which React takes alone but not
               inside an array (a fatal error that restarts Home) */
            if (!A.captionKept) {
              A.captionKept = true;
              log('caption is not an element; glyph left out');
            }
            return v;
          };
        })(original, name, glyph);
        getter.__aniketos = true;
        Object.defineProperty(text, key, {
          configurable: true, enumerable: d.enumerable, get: getter
        });
        once('stockCaption.' + key, id);
      } catch (e) { log('caption of ' + key + ' not replaced: ' + e); }
    }
  }

  function patchObject(o, id) {
    if (!o || (typeof o !== 'object' && typeof o !== 'function'))
      return;
    captionStockTabs(o.textBySpaceId, id);
    if (!EXTRA.length)
      return;
    var ids = o.spaceIds;
    if (Array.isArray(ids) && ids.indexOf('game') >= 0) A.spaceIds = ids;
    var text = o.textBySpaceId;
    var labels = o.accessibilityLabelsBySpaceId;
    for (var i = 0; i < EXTRA.length; i++) {
      var extra = EXTRA[i];
      if (Array.isArray(ids) && ids.indexOf('game') >= 0 &&
          ids.indexOf(extra.id) < 0) {
        ids.push(extra.id);
        once('spaceIds', id);
      }
      if (text && typeof text === 'object' && !(extra.id in text)) {
        text[extra.id] = extra.caption;
        once('textBySpaceId', id);
      }
      if (labels && typeof labels === 'object' && !(extra.id in labels)) {
        labels[extra.id] = extra.label;
        once('accessibilityLabelsBySpaceId', id);
      }
    }
    /* an object of functions on 11.40+, a class with static methods on 5.50 */
    var accessor = o.AppBrowseItemAccessor;
    if (accessor && (typeof accessor === 'object' ||
                     typeof accessor === 'function'))
      wrapAccessor(accessor, id);
  }

  /* The top bar's system icons (Search, Settings, Profile) are components
     exported by one module and shown in a fixed order written into the bar
     itself. Ours goes right after Search (between it and Settings): Search
     is replaced by a component that draws the original and then our button. The button is the same
     component Search uses, taken from the element Search renders, with our
     picture and press handler; the press is passed to the native side, which
     opens the menu. Drawn only while cfg.icon is set: the native side clears
     it once the bundle is in, if its byte patch added the icon already.
     cfg.glyph, when set, is a system icon id shown instead of our picture:
     the button then draws it as it draws Search's, in every state. */
  function findReact(o) {
    if (!A.React && o && typeof o.createElement === 'function' &&
        typeof o.memo === 'function' && o.Fragment) A.React = o;
  }
  function patchIcons(o, id) {
    if (!cfg.icon || A.patched.icon || !o) return;
    var Search = o.Search;
    if (!Search || !o.Settings || !o.Profile) return;
    /* Themes r2: the theme may have put its own Search here (moved out of
       the bar, or with its bar buttons): our button is still made from the
       bar's own Search, and the theme's one is drawn instead of it */
    var themed = Search.__aniketosThemeOrig ? Search : null;
    var base = themed ? Search.__aniketosThemeOrig : Search;
    var inner = typeof base === 'function' ? base : base && base.type;
    if (typeof inner !== 'function') return;
    var press = function () { log(':menu'); };
    var Both = function AniketosIcon(props) {
      var search = inner(props || {});
      var React = A.React;
      if (!React || !drawable(search))
        return React ? React.createElement(themed || inner, props) : null;
      var shown = themed ? React.createElement(themed, props) : search;
      if (A.off || !cfg.icon || !search || !search.type)
        return shown;
      var own = {};
      for (var key in search.props) own[key] = search.props[key];
      own.iconId = cfg.glyph || { uri: cfg.icon };
      own.onPress = press;
      own.title = '';
      own.key = 'aniketos';
      /* with the theme scripts in (a theme, or Home measured without one):
         not the theme's Search (moved, hidden, measured) */
      if (cfg.theme || globalThis.__aniketosThemeRT) own.testID = 'aniketos-hen';
      if (!A.IconBoundary) A.IconBoundary = makeIconBoundary(React);
      /* our button alone behind its own boundary: on 5.50 drawing it threw
         "Objects are not valid as a React child" and restarted Home; now a
         failure leaves Search as it is, without our button */
      return React.createElement(React.Fragment, null, shown,
          React.createElement(A.IconBoundary, { key: 'aniketos' },
              React.createElement(search.type, own)));
    };
    var replacement = A.React ? A.React.memo(Both) : Both;
    try {
      o.Search = replacement;
    } catch (e) {}
    if (o.Search !== replacement) {
      try {
        Object.defineProperty(o, 'Search', {
          enumerable: true, configurable: true,
          get: function () { return replacement; }
        });
      } catch (e) { log('Search not replaceable: ' + e); return; }
    }
    if (o.Search === replacement) once('icon', id);
  }

  /* The dot on an avatar (online, busy, appearing offline) is looked up by
     presence name in one table, each entry naming the dot's picture. With
     cfg.presence set, the names an avatar asks for when its owner is not
     online get that entry instead, so the dot shows as if they were. */
  function patchLamps(o, id) {
    var table = o && o.default;
    /* none asked for: no Proxy in every avatar's lookups (a change of the
       setting reloads the app) */
    if (!cfg.presence || A.patched.lamps || !table ||
        typeof table !== 'object' || !table.online || !table.busy ||
        !table.appearOffline || !('unavailable' in table) ||
        !table.online.iconId) return;
    if (typeof Proxy !== 'function') { log('lamps: no Proxy'); return; }
    var view = new Proxy(table, {
      get: function (target, key) {
        var forced = !A.off && cfg.presence && target[cfg.presence];
        if (forced && (key === 'none' || key === 'unavailable' ||
                       key === 'appearOffline'))
          return forced;
        return target[key];
      }
    });
    try { o.default = view; } catch (e) {}
    if (o.default !== view) {
      try {
        Object.defineProperty(o, 'default', {
          enumerable: true, configurable: true,
          get: function () { return view; }
        });
      } catch (e) { log('lamps not replaceable: ' + e); return; }
    }
    if (o.default === view) once('lamps', id);
  }

  /* Rounded tiles where Home is JavaScript (5.50; a Hermes Home is rounded
     by the byte patch, homeui_tile_patch.inc). The tile constants module
     (EXPERIENCE_SIZE, SCALED_EXP_SIZE, BORDER_RADIUS) holds the focus
     frame's style (focusContainer); the tile's own stylesheet has
     imageWrapper (the corner) and image (the size). Both get the user's
     corner, and the artwork view gets the size, the corner and
     overflow: 'hidden' itself (PUI ignores a parent's clipping). A rounded
     frame around square artwork looks broken, so the frame waits for the
     tile. */
  function patchTiles(o, id) {
    var percent = cfg.tileRounding;
    if (!HOME || typeof percent !== 'number' || percent < 0 ||
        A.patched.tiles || !o)
      return;
    var sheet = o.default;
    if (!sheet || typeof sheet !== 'object') return;
    if (typeof o.EXPERIENCE_SIZE === 'number' &&
        typeof o.SCALED_EXP_SIZE === 'number' && o.EXPERIENCE_SIZE > 0 &&
        sheet.focusContainer &&
        typeof sheet.focusContainer.borderRadius === 'number') {
      A.tileFocus = { style: sheet.focusContainer,
                      scale: o.SCALED_EXP_SIZE / o.EXPERIENCE_SIZE };
      return;
    }
    var wrap = sheet.imageWrapper, image = sheet.image;
    if (!wrap || !image || typeof wrap !== 'object' ||
        typeof image !== 'object' || typeof wrap.borderRadius !== 'number' ||
        typeof image.width !== 'number' || typeof image.height !== 'number')
      return;
    if (wrap === image) { once('tiles', id + ' (byte patch)'); return; }
    if (!A.tileFocus) { diag('tiles', false, 'focus frame style not found'); return; }
    var radius = Math.round(percent * (image.width / 2) / 100);
    try {
      var round = { width: image.width, height: image.height,
                    borderRadius: radius, overflow: 'hidden' };
      for (var key in round) { wrap[key] = round[key]; image[key] = round[key]; }
      A.tileFocus.style.borderRadius = radius * A.tileFocus.scale;
    } catch (e) { diag('tiles', false, 'styles fixed: ' + e); return; }
    if (wrap.borderRadius === radius && image.overflow === 'hidden')
      once('tiles', id);
    else diag('tiles', false, 'styles did not take the corner');
  }

  /* A custom tab's row is the native side's query, which a change of the
     tab's titles (a game added from the Options menu, one taken out) does
     not make Home ask again. Home's store of titles is told to fetch every
     row again, as Home does itself when its apps change: by calling the
     listeners Home gave it. When to: the tabs revision, read through
     Home's registry module, which the native side answers for our key. */
  var F = { watch: !!cfg.tabsWatch, rev: -1, listeners: [], nm: null,
            asking: false };
  function tabsRevision() {
    var nm = F.nm;
    if (!nm || typeof nm.Get !== 'function') return Promise.resolve(null);
    var asked;
    try { asked = nm.Get({ keys: ['aniketos.home_tabs'] }); }
    catch (e) { return Promise.resolve(null); }
    return Promise.resolve(asked).then(function (answer) {
      if (typeof answer !== 'string') return null;
      var state = JSON.parse(answer);
      return state && typeof state.rev === 'number' ? state.rev : null;
    }, function () { return null; });
  }
  function refreshRows() {
    for (var i = 0; i < F.listeners.length; i++) {
      try { F.listeners[i](); } catch (e) { log('tabs: refresh ' + e); }
    }
  }
  function askTabs() {
    if (F.asking) return;
    F.asking = true;
    tabsRevision().then(function (rev) {
      F.asking = false;
      if (rev === null) return;
      if (F.rev >= 0 && rev !== F.rev) refreshRows();
      F.rev = rev;
    }, function () { F.asking = false; });
  }
  /* The websites kept among the media apps. They are in no database: their
     rows are put in with the Media row as it comes back from the store, in
     front, because Home cuts the list to its length. A row is what the store's query
     gives, and pressing it opens deeplinkUri, here the browser with the
     marker that makes its card (web_browser_inject_js.inc) full screen. The
     list is read through the registry module, which the native side answers
     (aniketos.web_tiles), as the tabs revision is. */
  var W = { rev: cfg.webTiles ? cfg.webTiles.rev : 0,
            tiles: cfg.webTiles ? cfg.webTiles.tiles : [], asking: false,
            raw: '' };
  function tileLink(url) {
    return 'pscontrolcenter:main?target=action-card&type=ActionCardWebBrowser' +
           '&mode=selected&anchor=' +
           encodeURIComponent(JSON.stringify({ vertical: 'center',
                                               horizontal: 'center' })) +
           '&param=' +
           encodeURIComponent(JSON.stringify({
             url: url, hideHeader: true,
             webviewProps: { aniketosFull: url } }));
  }
  function isTile(titleId) {
    for (var i = 0; i < W.tiles.length; i++)
      if (W.tiles[i].id === titleId) return true;
    return false;
  }
  /* the theme's row filters leave our websites alone */
  A.isHostTile = isTile;
  function addTiles(results, spaces) {
    var row = results && Array.isArray(spaces) &&
              results[spaces.indexOf('media')];
    if (!row || !Array.isArray(row.items)) return;
    var rows = [];
    for (var i = 0; i < W.tiles.length; i++) {
      var tile = W.tiles[i];
      rows.push({ titleId: tile.id, titleName: tile.name,
                  deeplinkUri: tileLink(tile.url),
                  icon0PathWithTs: tile.icon || undefined,
                  pinnedStatus: 'notPinnable' });
    }
    row.items = rows.concat(row.items);
  }
  /* The user's own icons (ShellUI/icons/TITLEID.gif ...): the tile row is
     pointed at the file, so Home loads it like any icon and the native side
     makes it play. Home caches icons by path, so this is how a reload of
     Home picks them up at all. */
  var GI = cfg.gameIcons || { on: false, icons: {} };
  function useIcons(results) {
    if (!GI.on || !Array.isArray(results)) return;
    for (var r = 0; r < results.length; r++) {
      var items = results[r] && results[r].items;
      if (!Array.isArray(items)) continue;
      for (var i = 0; i < items.length; i++) {
        var item = items[i];
        var path = item && GI.icons[item.titleId];
        if (path) item.icon0PathWithTs = path;
      }
    }
  }
  function askTiles() {
    var nm = F.nm;
    if (W.asking || !nm || typeof nm.Get !== 'function') return;
    W.asking = true;
    var asked;
    try { asked = nm.Get({ keys: ['aniketos.web_tiles'] }); }
    catch (e) { W.asking = false; return; }
    Promise.resolve(asked).then(function (answer) {
      W.asking = false;
      if (typeof answer !== 'string' || answer === W.raw) return;
      W.raw = answer;
      var state = JSON.parse(answer);
      if (!state || state.rev === W.rev || !Array.isArray(state.tiles))
        return;
      W.rev = state.rev;
      W.tiles = state.tiles;
      refreshRows();
    }).then(null, function (e) { W.asking = false; log('tiles: ' + e); });
  }
  /* The tabs revision and the websites, asked together every 2 s while Home
     has rows to fetch again, and not in the background. */
  function watchRows() {
    var ask = function () {
      if (A.off || away(ask)) return;
      setTimeout(ask, 2000);
      if (!F.listeners.length) return;
      if (F.watch) askTabs();
      askTiles();
    };
    setTimeout(ask, 2000);
  }
  function patchTitles(o, id) {
    var store = o && o.default;
    if (!HOME || A.patched.titles || !store ||
        typeof store.fetchTitleByUserId !== 'function' ||
        typeof store.addListener !== 'function') return;
    var query = store.fetchTitleByUserId;
    store.fetchTitleByUserId = function () {
      if (A.off) return query.apply(this, arguments);
      return Promise.resolve(query.apply(this, arguments)).then(function (rows) {
        try { addTiles(rows, o.spaceIds); }
        catch (e) { log('tiles: ' + e); }
        try { useIcons(rows); }
        catch (e) { log('icons: ' + e); }
        return rows;
      });
    };
    var touch = store.updateLastAccessTimeUser;
    if (typeof touch === 'function')
      store.updateLastAccessTimeUser = function (titleId) {
        if (A.off || !isTile(titleId)) return touch.apply(this, arguments);
      };
    var listen = store.addListener;
    store.addListener = function (handler) {
      if (typeof handler === 'function') F.listeners.push(handler);
      return listen.apply(this, arguments);
    };
    var unlisten = store.removeListener;
    if (typeof unlisten === 'function')
      store.removeListener = function (handler) {
        var at = F.listeners.indexOf(handler);
        if (at >= 0) F.listeners.splice(at, 1);
        return unlisten.apply(this, arguments);
      };
    once('titles', id);
    watchRows();
  }
  /* The Control Center owns an action card's place on screen and keeps a card
     within a limit of its own (under the screen's width). The browser's
     full screen (web_browser_inject_js.inc) is the one size asked for past
     it: that exact size goes through, every other as before. Read as a data
     property: re-exporting modules have this name as a getter. */
  function patchCardSize(o, id) {
    if (cfg.app !== 'control-center' || A.patched.cardSize || !o ||
        typeof o !== 'object')
      return;
    var d = Object.getOwnPropertyDescriptor(o, 'normalizeSelectedSize');
    if (!d || typeof d.value !== 'function') return;
    var stock = d.value;
    var wrapped = function (preset, height, width) {
      if (!A.off && width === 1920 && height === 1080)
        return { preset: preset || null, height: height, width: width };
      return stock.apply(this, arguments);
    };
    try { o.normalizeSelectedSize = wrapped; } catch (e) {}
    if (Object.getOwnPropertyDescriptor(o, 'normalizeSelectedSize').value ===
        wrapped)
      once('cardSize', id);
  }
  /* The hub viewer of the row hears of every tile that gets the focus:
     its space is the one in front for L1/R1 when the scene is not known
     (currentSpace). */
  function patchHubViewer(o, id) {
    var use = o && o.useHubViewer;
    if (A.patched.hubViewer || typeof use !== 'function') return;
    var wrapped = function () {
      var options = arguments[0];
      if (!A.off && options && typeof options.onChange === 'function') {
        var change = options.onChange;
        if (!change.__aniketos) {
          if (A.changeOf !== change) {
            A.changeOf = change;
            A.change = function (experience) {
              if (experience && typeof experience.spaceId === 'string')
                A.space = experience.spaceId;
              return change.apply(this, arguments);
            };
            A.change.__aniketos = true;
          }
          options.onChange = A.change;
        }
      }
      return use.apply(this, arguments);
    };
    try { o.useHubViewer = wrapped; } catch (e) {}
    if (o.useHubViewer === wrapped) once('hubViewer', id);
  }

  /* Home's space atom tells the module exporting getLocationScene (its
     telemetry scene) of every space it moves to, at once and whoever moved
     it: its own L1/R1, the tab bar, a deeplink, ours. Data properties only
     (re-exporting modules have getters). */
  function findScene(o, id) {
    if (A.scene || !EXTRA.length || !o || typeof o !== 'object') return;
    var get = Object.getOwnPropertyDescriptor(o, 'getLocationScene');
    var set = Object.getOwnPropertyDescriptor(o, 'setLocationScene');
    if (get && set && typeof get.value === 'function' &&
        typeof set.value === 'function') {
      A.scene = get.value;
      once('scene', id);
    }
  }
  /* The space in front: the scene when it is one of the tab bar's (not the
     profile's or the boot's), else the last one we heard of. */
  function currentSpace(ids) {
    try {
      var scene = A.scene ? A.scene() : null;
      if (ids.indexOf(scene) >= 0) return scene;
    } catch (e) {}
    return A.space;
  }
  /* L1 and R1 move between the spaces of the tab bar, in its order (only
     the visible tabs are in it). Home's own handlers know two (R1 from Games
     to Media, L1 back); with ours they go on through the custom tabs and
     back, with the same sound and the same move. */
  function neighbour(step) {
    var ids = A.spaceIds;
    if (!Array.isArray(ids)) return null;
    var space = currentSpace(ids);
    /* Games -> Media and Media -> Games stay Home's own */
    if (space === (step > 0 ? 'game' : 'media')) return null;
    var at = ids.indexOf(space);
    var next = at < 0 ? null : ids[at + step];
    return typeof next === 'string' ? next : null;
  }
  function patchSpaceFocus(o, id) {
    var use = o && o.useSpaceFocus;
    if (!HOME || A.patched.spaceFocus || typeof use !== 'function') return;
    var cache = { right: null, left: null, go: null, value: null };
    var move = function (go, space) {
      try {
        var sound = A.rn && A.rn.SystemSoundPS;
        if (sound && typeof sound.playByID === 'function')
          sound.playByID('psfx_change_space');
      } catch (e) {}
      log('space ' + A.space + ' -> ' + space);
      A.space = space;
      go(space);
      return false;
    };
    var wrapped = function () {
      var focus = use.apply(this, arguments);
      if (A.off) return focus;
      try {
        if (!focus || typeof focus.onRKeyDown !== 'function' ||
            typeof focus.onLKeyDown !== 'function' ||
            typeof focus.focusSpaceDefaultPosition !== 'function')
          return focus;
        var right = focus.onRKeyDown, left = focus.onLKeyDown;
        var go = focus.focusSpaceDefaultPosition;
        A.go = go; /* turnOff takes Home back to Games with it */
        /* Home's handlers keep their identity across renders; so do ours */
        if (cache.right !== right || cache.left !== left || cache.go !== go) {
          cache.right = right;
          cache.left = left;
          cache.go = go;
          cache.value = {
            right: function (event) {
              var next = event && event.keyEventType === 'Down'
                             ? neighbour(1) : null;
              if (next) return move(go, next);
              return right.apply(this, arguments);
            },
            left: function (event) {
              var next = event && event.keyEventType === 'Down'
                             ? neighbour(-1) : null;
              if (next) return move(go, next);
              return left.apply(this, arguments);
            }
          };
        }
        var own = {};
        for (var key in focus) own[key] = focus[key];
        own.onRKeyDown = cache.value.right;
        own.onLKeyDown = cache.value.left;
        return own;
      } catch (e) { log('spaces: ' + e); }
      return focus;
    };
    try { o.useSpaceFocus = wrapped; } catch (e) {}
    if (o.useSpaceFocus === wrapped) once('spaceFocus', id);
  }
  /* React Native's own module: the native modules. */
  function findNative(o, id) {
    if (F.nm || !o || typeof o !== 'object' || !('AppRegistry' in o)) return;
    A.rn = o;
    diag('react-native', true, 'module ' + id);
    try {
      var modules = o.NativeModules;
      if (modules && modules.VshNMRegistryModule)
        F.nm = modules.VshNMRegistryModule;
    } catch (e) {}
    diag('NativeModules.VshNMRegistryModule', !!F.nm,
         F.nm ? '' : 'react-native in module ' + id + ', module absent');
    if (F.nm)
      diag('VshNMRegistryModule.Get', typeof F.nm.Get === 'function',
           typeof F.nm.Get === 'function' ? '' : 'module present, no Get');
  }

  /* The app behind a game or another app: AppState 'background', where the
     apps pause their own media, and nothing of ours shows. The clock's
     redraws and the asks wait there and go on at once when it is back; any
     other state, or no AppState, runs them as before. */
  var BG = { state: null, waiting: [], told: false };
  function back(next) {
    if (next === 'background') return;
    var waiting = BG.waiting;
    BG.waiting = [];
    for (var i = 0; i < waiting.length; i++) {
      try { waiting[i](); } catch (e) { log('back: ' + e); }
    }
  }
  /* True while in the background, `job` then run once the app is back. */
  function away(job) {
    try {
      if (BG.state === null && A.rn) {
        BG.state = false;
        A.rn.AppState.addEventListener('change', back);
        BG.state = A.rn.AppState;
      }
      if (!BG.state || BG.state.currentState !== 'background') return false;
    } catch (e) {
      BG.state = false;
      log('app state: ' + e);
      return false;
    }
    if (BG.waiting.indexOf(job) < 0) BG.waiting.push(job);
    if (!BG.told) {
      BG.told = true;
      log(cfg.app + ' in the background: clock and asks wait');
    }
    return true;
  }

  /* The custom clock, drawn by the app's own clock (Home and the Control
     Center have the same component). Sony's clock (the module exporting
     `Clock`) is a View holding one Text whose text is the time, from a
     timer that sets it again only when the minute changes. Ours draws
     that same element, with the same View, Text, style and timing, and with
     the user's settings: seconds, a 12- or 24-hour form, the colour and size,
     and the date as a second Text inside the same View. Being part of the
     clock, the date is laid out, moved, faded and hidden with it, and the
     clock's width comes from React's layout of the text it really shows.
     The system's time format is Sony's own (the time cache's toTime). The
     settings are read through the app's registry module (aniketos.clock),
     which the native side answers. */
  var CK = { cfg: cfg.clock || null, rev: 0, raw: '', cache: null,
             component: null, shown: [], told: false, failed: false };
  function pad(n) { return n < 10 ? '0' + n : '' + n; }
  function clockTime(now, stock) {
    var c = CK.cfg, h = now.getHours(), mm = pad(now.getMinutes());
    var ss = pad(now.getSeconds());
    if (c.hour === 1)
      return pad(h) + ':' + mm + (c.seconds ? ':' + ss : '');
    if (c.hour === 2)
      return ((h % 12) || 12) + ':' + mm + (c.seconds ? ':' + ss : '') +
             ' ' + (h < 12 ? c.am : c.pm);
    var text = stock;
    try {
      if (CK.cache) text = CK.cache.toTime(now);
    } catch (e) {}
    if (typeof text !== 'string') return stock;
    /* the seconds after the minutes, with the language's separator */
    return c.seconds
               ? text.replace(/(\d)([:.])(\d\d)(?!\d)/, '$1$2$3$2' + ss)
               : text;
  }
  function clockDate(now) {
    var c = CK.cfg, parts = [];
    var day = pad(now.getDate());
    var month = c.months ? c.months[now.getMonth()]
                         : pad(now.getMonth() + 1);
    var year = c.year ? '' + now.getFullYear() : '';
    if (c.order === 2) parts = [month, day, year];
    else if (c.order === 3) parts = [year, month, day];
    else parts = [day, month, year];
    var text = '';
    for (var i = 0; i < parts.length; i++)
      if (parts[i]) text += (text ? c.sep : '') + parts[i];
    if (c.weekdays) text = c.weekdays[now.getDay()] + ', ' + text;
    return text;
  }
  /* Text takes only the sizes of React Native's FontSizePS table (any other
     is a fatal error); the size asked for is taken to the nearest of them.
     0 when there is no table: the Text keeps the size it has. */
  function fontSize(px) {
    if (!CK.sizes) {
      CK.sizes = [];
      var table = A.rn && A.rn.FontSizePS;
      for (var name in table)
        if (typeof table[name] === 'number' && table[name] > 0 &&
            name.indexOf('5X') < 0)
          CK.sizes.push(table[name]);
      diag('react-native.FontSizePS', CK.sizes.length > 0,
           CK.sizes.length ? CK.sizes.length + ' sizes'
                           : 'no sizes; the clock keeps its size');
    }
    var best = 0;
    for (var i = 0; i < CK.sizes.length; i++)
      if (!best || Math.abs(CK.sizes[i] - px) < Math.abs(best - px))
        best = CK.sizes[i];
    return best;
  }
  /* An animated theme's colour at this moment, worked out as the native side
     does (clock_format.cpp json_animation: GlobalTheme::Color, or the
     background's Rainbow from EvaluateAnimation); null while it is still. */
  function hsv(h, s, v) {
    h = (h % 360 + 360) % 360;
    var c = v * s, x = c * (1 - Math.abs(h / 60 % 2 - 1)), i = h / 60;
    var rgb = i < 1 ? [c, x, 0] : i < 2 ? [x, c, 0] : i < 3 ? [0, c, x] :
              i < 4 ? [0, x, c] : i < 5 ? [x, 0, c] : [c, 0, x];
    return [rgb[0] + v - c, rgb[1] + v - c, rgb[2] + v - c];
  }
  function hex(v) {
    /* in single precision, as the native side rounds */
    v = Math.round(Math.fround(Math.fround(v) * 255));
    v = Math.max(0, Math.min(255, v));
    return (v < 16 ? '0' : '') + v.toString(16);
  }
  function animColor() {
    var a = CK.cfg && CK.cfg.on && CK.cfg.anim;
    if (!a) return null;
    var ms = Math.max(0, Date.now() - a.o), rgb, p, k;
    if (a.m === 0) {
      ms -= ms % 50;
      rgb = hsv(a.h + ms / 1000 * a.sp * 45 % 360, a.s, a.v);
    } else {
      ms -= ms % 16;
      p = ms % 120000 * 0.001 * a.sp;
      if (a.m === 3) {
        k = 0.62 + 0.38 * (Math.sin(p * 3) * 0.5 + 0.5);
        rgb = [a.r * k, a.g * k, a.b * k];
      } else if (a.m === 4) {
        rgb = hsv(188 + Math.sin(p * 1.8) * 16, 0.9, 1);
      } else {
        rgb = hsv(p * 70, 1, 1);
      }
    }
    return '#' + hex(rgb[0]) + hex(rgb[1]) + hex(rgb[2]);
  }
  /* Our top-bar button, gone for good when drawing it fails; x5Guard's
     report names the error and the components around it. */
  function makeIconBoundary(React) {
    function AniketosIconBoundary(props) {
      React.Component.call(this, props);
      this.state = { failed: A.iconFailed === true };
    }
    var Boundary = AniketosIconBoundary;
    Boundary.prototype = Object.create(React.Component.prototype);
    Boundary.prototype.constructor = Boundary;
    Boundary.getDerivedStateFromError = function () { return { failed: true }; };
    Boundary.prototype.componentDidCatch = function (error, info) {
      A.iconFailed = true;
      try {
        var text = error && error.message ? error.message : String(error);
        var names = String(info && info.componentStack || '')
                        .replace(/^\s+|\s+$/g, '').split(/\n\s*/)
                        .slice(0, 3).map(function (l) {
                          return l.replace(/^(in|at) /, '')
                                  .replace(/ \(.*$/, '');
                        }).join('<');
        log('icon failed: ' + text + ' | ' + names);
        diag('icon drawn', false, text.slice(0, 60) + ' in ' + names);
      } catch (e) {}
    };
    Boundary.prototype.render = function () {
      return this.state.failed ? null : this.props.children;
    };
    return Boundary;
  }
  /* Draws Sony's clock instead of ours if ours fails while React draws it */
  function makeBoundary(React) {
    function AniketosClockBoundary(props) {
      React.Component.call(this, props);
      this.state = { failed: false };
    }
    var Boundary = AniketosClockBoundary;
    Boundary.prototype = Object.create(React.Component.prototype);
    Boundary.prototype.constructor = Boundary;
    Boundary.getDerivedStateFromError = function () { return { failed: true }; };
    Boundary.prototype.componentDidCatch = function (e) { clockFailed(e); };
    Boundary.prototype.render = function () {
      return this.state.failed ? this.props.fallback : this.props.children;
    };
    return Boundary;
  }
  /* Sony's clock element with our text in its Text and the date under it */
  function dressClock(element) {
    var React = A.React, c = CK.cfg;
    var props = element && element.props;
    var text = props && props.children;
    if (!React || !text || !text.props || typeof props.testID !== 'string' ||
        text.props.testID !== props.testID + '-text' ||
        typeof text.props.children !== 'string')
      return element;
    CK.told = true; /* reported in the alive line */
    diag('clock element', true, 'View with a Text, testID ' + props.testID);
    if (!c || !c.on) return element;
    var now = new Date(), key;
    var own = {};
    for (key in text.props) own[key] = text.props[key];
    var moving = animColor();
    var look = { color: moving || c.tc };
    var size = c.ts > 0 ? fontSize(c.ts) : 0;
    if (size) look.fontSize = size;
    own.style = [text.props.style, look];
    own.children = clockTime(now, text.props.children);
    own.key = 'time';
    /* the native label hooks leave a clock with this ending alone
       (clock_label.cpp, kScriptClockMark) */
    own.testID = text.props.testID + '.aniketos';
    var children = [React.createElement(text.type, own)];
    if (c.date) {
      var date = { position: 'absolute', top: '100%', left: -300, right: -300,
                   marginTop: c.gap, textAlign: 'center', color: moving || c.dc };
      size = fontSize(c.ds);
      if (size) date.fontSize = size;
      children.push(React.createElement(text.type, {
        key: 'date', testID: props.testID + '-date', numberOfLines: 1,
        style: date, children: clockDate(now)
      }));
    }
    var view = {};
    for (key in props) view[key] = props[key];
    view.children = children;
    if (!CK.Boundary) CK.Boundary = makeBoundary(React);
    return React.createElement(CK.Boundary, { fallback: element },
                               React.createElement(element.type, view));
  }
  function clockKey() {
    var c = CK.cfg, now = new Date();
    if (!c || !c.on) return CK.rev;
    return CK.rev + '|' + clockTime(now, '') + '|' +
           (c.date ? clockDate(now) : '') + '|' + (animColor() || '');
  }
  /* Every clock drawn again now (the theme moved its place) */
  A.redrawClock = function () {
    CK.rev++;
    for (var i = 0; i < CK.shown.length; i++) CK.shown[i]();
  };
  /* A failure of ours leaves Sony's clock as it is, for good */
  function clockFailed(e) {
    if (!CK.failed) log('clock: ' + e);
    CK.failed = true;
  }
  /* Redraws one clock at the next change of what it shows: about 15 times a
     second while the colour moves, else the next second or minute (Sony's
     own minute redraws it too); never while it is Sony's clock. `redraw`
     gets clockKey() and draws again only when it changed. Returns the stop. */
  function tickClock(redraw) {
    var timer = null, live = true;
    var schedule = function () {
      var c = CK.cfg, unit = c && c.seconds ? 1000 : 60000;
      if (c && c.on)
        timer = setTimeout(step, c.anim ? 66 : unit - Date.now() % unit);
    };
    var step = function () {
      clearTimeout(timer);
      timer = null;
      if (CK.failed || A.off || !live || away(step)) return;
      try { redraw(clockKey()); } catch (e) { clockFailed(e); return; }
      schedule();
    };
    CK.shown.push(step); /* redrawn at once when the settings change */
    schedule();
    return function () {
      clearTimeout(timer);
      live = false;
      CK.shown.splice(CK.shown.indexOf(step), 1);
    };
  }
  /* What React may draw: anything else (5.50 handed back the global object)
     restarts Home with "Objects are not valid as a React child". */
  function drawable(element) {
    return element === null || typeof element === 'string' ||
           typeof element === 'number' || A.React.isValidElement(element);
  }
  function makeClock(inner) {
    var Clock = function AniketosClock(props) {
      var React = A.React;
      var element = null, ok = false;
      try {
        element = inner(props); /* Sony's hooks, then ours */
        ok = drawable(element);
      } catch (e) { clockFailed(e); }
      var shown = React.useState(null);
      React.useEffect(function () { return tickClock(shown[1]); }, []);
      if (!ok) {
        clockFailed('not an element');
        return React.createElement(inner, props);
      }
      if (CK.failed || A.off) return element;
      try {
        return dressClock(element);
      } catch (e) { clockFailed(e); }
      return element;
    };
    return A.React.memo(Clock);
  }
  /* 5.50: Sony's clock is a class (PureComponent), which must not be called
     as a function; its render is dressed instead, and the instance redrawn
     with forceUpdate. */
  function dressClassClock(Stock) {
    var proto = Stock.prototype;
    if (proto.__aniketos) return Stock;
    var render = proto.render, mount = proto.componentDidMount,
        unmount = proto.componentWillUnmount;
    proto.render = function () {
      var element = render.apply(this, arguments);
      if (CK.failed || A.off || !drawable(element)) return element;
      try { return dressClock(element); } catch (e) { clockFailed(e); }
      return element;
    };
    proto.componentDidMount = function () {
      var self = this, key = null;
      this.__aniketosStop = tickClock(function (next) {
        if (next !== key) { key = next; self.forceUpdate(); }
      });
      if (mount) return mount.apply(this, arguments);
    };
    proto.componentWillUnmount = function () {
      if (this.__aniketosStop) this.__aniketosStop();
      if (unmount) return unmount.apply(this, arguments);
    };
    proto.__aniketos = true;
    return Stock;
  }
  /* Asked every 2 s, and every 100 ms while the Shell Menu is open (hot),
     where the clock's colour and format are edited; a change is drawn at
     once, not at the clock's next second. Not in the background. */
  function watchClock() {
    var later = function () {
      setTimeout(ask, CK.cfg && CK.cfg.hot ? 100 : 2000);
    };
    var ask = function () {
      var nm = F.nm, asked;
      if (A.off || away(ask)) return;
      if (!nm || typeof nm.Get !== 'function') return later();
      try { asked = nm.Get({ keys: ['aniketos.clock'] }); }
      catch (e) { return later(); }
      Promise.resolve(asked).then(function (answer) {
        later();
        if (typeof answer !== 'string' || answer === CK.raw) return;
        try {
          var next = JSON.parse(answer);
          if (!next || typeof next !== 'object') return;
          CK.raw = answer;
          CK.cfg = next;
          CK.rev++;
        } catch (e) { log('clock: ' + e); return; }
        for (var i = 0; i < CK.shown.length; i++) CK.shown[i]();
      }, later);
    };
    later();
  }
  /* The time cache (toTime) the clock formats the system's time with. */
  function patchClockCache(o) {
    if (!CK.cache && o && typeof o.toTime === 'function' &&
        typeof o.onCacheUpdate === 'function' &&
        typeof o.updateCache === 'function') {
      CK.cache = o;
      diag('clockCache', true, 'toTime, onCacheUpdate, updateCache');
    }
  }
  /* The module's `Clock` is a getter that loads the clock when first asked
     for; the module's exports are put behind an object whose `Clock` is ours,
     everything else read through to the original. */
  function patchClock(module, id) {
    var exports = module && module.exports;
    if (!CK.cfg || A.patched.clock || !exports ||
        typeof exports !== 'object' || !A.React ||
        typeof A.React.useState !== 'function')
      return;
    var d = Object.getOwnPropertyDescriptor(exports, 'Clock');
    if (!d || !(d.get || d.value)) return;
    var view = Object.create(exports);
    Object.defineProperty(view, 'Clock', {
      enumerable: true, configurable: true,
      get: function () {
        if (CK.component) return CK.component;
        var stock = d.get ? d.get.call(exports) : d.value;
        var inner = stock && typeof stock === 'object' &&
                    typeof stock.type === 'function' && !stock.compare
                        ? stock.type
                        : stock;
        if (typeof inner !== 'function') return stock;
        var proto = inner.prototype;
        if (proto && proto.isReactComponent) {
          if (inner !== stock || typeof proto.render !== 'function')
            return stock;
          CK.component = dressClassClock(inner);
          diag('clock shape', true, 'class');
        } else {
          CK.component = makeClock(inner);
        }
        return CK.component;
      }
    });
    module.exports = view;
    once('clock', id);
    watchClock();
  }

  /* An error React Native reports (fatal ones restart the app) is written to
     our log too, before React Native's own handler gets it. ErrorUtils comes
     with the bundle, so this is tried as modules come in. */
  function watchErrors() {
    var utils = globalThis.ErrorUtils;
    if (A.errorsWatched || !utils ||
        typeof utils.setGlobalHandler !== 'function')
      return;
    A.errorsWatched = true;
    diag('ErrorUtils', true, 'setGlobalHandler');
    var wrap = function (handler) {
      if (typeof handler !== 'function' || handler.__aniketos) return handler;
      var wrapped = function (error, fatal) {
        try {
          var text = (error && error.message ? error.message : String(error));
          log((fatal ? 'fatal error: ' : 'error: ') + text +
              ' | ' + String(error && error.stack).slice(0, 240));
          /* a fatal one restarts the app: x5Guard's report says why */
          if (fatal) {
            /* React's own frames say little: what it found, and which of
               our patches were in by then, point at the one to blame */
            var found = /found: ([^)]{0,40})/.exec(text);
            var keys = [];
            for (var k in A.patched)
              keys.push(k.replace('AppBrowseItemAccessor.setSearchCondition',
                                  'accessor').replace('stockCaption.', 'cap.'));
            diag('fatal error', false,
                 (found ? 'child ' + found[1] : text.slice(0, 40)) +
                 '; patched: ' + keys.reverse().join(','));
          }
        } catch (e) {}
        return handler.apply(this, arguments);
      };
      wrapped.__aniketos = true;
      return wrapped;
    };
    var set = utils.setGlobalHandler;
    utils.setGlobalHandler = function (handler) {
      return set.call(this, wrap(handler));
    };
    try {
      if (typeof utils.getGlobalHandler === 'function')
        set.call(utils, wrap(utils.getGlobalHandler()));
    } catch (e) {}
  }

  /* Our patches step back for good: every wrapper above checks A.off when
     it is called and does what the system's own does, and the custom tabs
     leave the tab bar. */
  function turnOff(why) {
    if (A.off) return;
    A.off = true;
    var ids = A.spaceIds;
    var space = Array.isArray(ids) ? currentSpace(ids) : null;
    log('patches off: ' + why + ' (space ' + space + ')');
    for (var i = 0; Array.isArray(ids) && i < EXTRA.length; i++) {
      var at = ids.indexOf(EXTRA[i].id);
      if (at >= 0) ids.splice(at, 1);
    }
    /* in a custom tab that just left the bar, Home's own L1/R1 know only
       Games and Media: back to Games, or the player is stuck there */
    if (space && extraSpace(space) && typeof A.go === 'function') {
      try { A.space = 'game'; A.go('game'); }
      catch (e) { log('back to Games: ' + e); }
    }
  }
  /* A render error anywhere in the app: what React says and where (its
     component stack, each line of it in our log). */
  function renderError(error, info, fatal) {
    var text = error && error.message ? error.message : String(error);
    log((fatal ? 'render error again, patches already off: '
               : 'render error: ') + text.slice(0, 300));
    var stack = String(info && info.componentStack || '').split('\n');
    var names = [], lines = 0;
    for (var i = 0; i < stack.length && lines < 80; i++) {
      var line = stack[i].replace(/^\s+|\s+$/g, '');
      if (!line) continue;
      /* the components nearest the error, host views (lower case) left out */
      var name = line.replace(/^(in|at) /, '').split(' ')[0];
      if (names.length < 3 && /^[A-Z]/.test(name)) names.push(name);
      log('render stack: ' + line.slice(0, 200));
      lines++;
    }
    diag('render error', false, text.slice(0, 60) + ' in ' + names.join('<'));
  }
  /* The app's root inside our error boundary. The first error turns our
     patches off and draws the tree again, the system's own; an error with
     them off already is logged the same way, then thrown on to React Native
     as before (a fatal one restarts the app). */
  function guardRoot(Root) {
    var React = A.React;
    if (!React || typeof React.Component !== 'function' || !Root)
      return Root;
    function AniketosGuard(props) {
      React.Component.call(this, props);
      this.state = { error: null, after: false, rethrow: false, round: 0 };
    }
    var Guard = AniketosGuard;
    Guard.prototype = Object.create(React.Component.prototype);
    Guard.prototype.constructor = Guard;
    Guard.getDerivedStateFromError = function (error) {
      return { error: error || new Error('render error'), after: !!A.off };
    };
    Guard.prototype.componentDidCatch = function (error, info) {
      try { renderError(error, info, this.state.after); } catch (e) {}
      if (this.state.after) {
        this.setState({ rethrow: true });
        return;
      }
      turnOff('render error');
      this.setState(function (state) {
        return { error: null, after: false, round: state.round + 1 };
      });
    };
    Guard.prototype.render = function () {
      if (this.state.error) {
        if (this.state.rethrow) throw this.state.error;
        return null;
      }
      var props = {};
      for (var key in this.props) props[key] = this.props[key];
      props.key = 'round' + this.state.round;
      return React.createElement(Root, props);
    };
    return Guard;
  }
  /* AppRegistry, by what it exports: each app registered from then on has
     its root behind guardRoot. */
  function patchRegistry(o, id) {
    if (A.patched.rootGuard || !o || typeof o !== 'object') return;
    var d = Object.getOwnPropertyDescriptor(o, 'registerComponent');
    var run = Object.getOwnPropertyDescriptor(o, 'runApplication');
    if (!d || typeof d.value !== 'function' || !run ||
        typeof run.value !== 'function')
      return;
    var register = d.value;
    var wrapped = function (key, provider) {
      if (typeof provider === 'function') {
        var args = Array.prototype.slice.apply(arguments);
        args[1] = function () {
          var Root = provider.apply(this, arguments);
          try { return A.off ? Root : guardRoot(Root); } catch (e) {
            log('root guard: ' + e);
          }
          return Root;
        };
        return register.apply(this, args);
      }
      return register.apply(this, arguments);
    };
    try { o.registerComponent = wrapped; } catch (e) {}
    if (o.registerComponent === wrapped) once('rootGuard', id);
  }

  function patchModule(module, id) {
    if (A.off) return;
    try {
      watchErrors();
      var exports = module && module.exports;
      findReact(exports);
      if (exports && exports.default) findReact(exports.default);
      if (A.React) diag('React', true, 'module ' + id);
      findNative(exports, id);
      patchRegistry(exports, id);
      if (exports) patchRegistry(exports.default, id);
      if (exports) patchClockCache(exports.default);
      patchClock(module, id);
      patchTitles(exports, id);
      patchCardSize(exports, id);
      patchHubViewer(exports, id);
      findScene(exports, id);
      patchSpaceFocus(exports, id);
      patchIcons(exports, id);
      patchLamps(exports, id);
      patchTiles(exports, id);
      patchObject(exports, id);
      if (exports && exports.default) patchObject(exports.default, id);
    } catch (e) {
      A.errors++;
      log('error in module ' + id + ': ' + e);
    }
  }

  /* every module once it has run (diag_prelude_js.inc) */
  if (typeof globalThis.__aniketosModules === 'function')
    globalThis.__aniketosModules(patchModule, diag);

  /* Home up and drawing: the native side stops treating this start as
     unconfirmed. */
  /* The shapes this start needs, by its settings; each one not found by
     now is a miss in x5Guard's report. */
  function summary() {
    var need = ['module system', 'React', 'react-native',
                'NativeModules.VshNMRegistryModule', 'ErrorUtils'];
    var later = ['clock element', 'clockCache', 'rootGuard'];
    if (HOME) need.push('titles', 'spaceFocus', 'hubViewer');
    else need.push('cardSize');
    if (EXTRA.length) {
      need.push('spaceIds', 'textBySpaceId', 'scene',
                'AppBrowseItemAccessor.setSearchCondition');
      later.push('accessibilityLabelsBySpaceId');
    }
    var stock = HOME && cfg.stockCaptions;
    for (var key in stock)
      if (stock[key] && (stock[key][0] || stock[key][1]))
        need.push('stockCaption.' + key);
    if (cfg.icon) need.push('icon');
    if (cfg.presence) need.push('lamps');
    if (HOME && cfg.tileRounding >= 0) later.push('tiles');
    if (CK.cfg) need.push('clock');
    diag.summary(need, later);
  }
  setTimeout(function () {
    try { summary(); } catch (e) {}
    log('alive app=' + cfg.app + ' patched=' + JSON.stringify(A.patched) +
        ' errors=' + A.errors + ' off=' + !!A.off + ' modules=' + (globalThis.__aniketosModules ?
                       globalThis.__aniketosModules.describe() : 'none') +
        ' clock=' + (CK.failed ? 'failed' : CK.told ? 'drawn' : 'stock') +
        ' spaces=' + JSON.stringify(A.spaceIds || null));
  }, 8000);
  log('installed app=' + cfg.app);
})();)JS"
